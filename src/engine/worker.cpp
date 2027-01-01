#include <bit>
#include "worker.h"
#include "style_limits.h"
#include "engine.h"
#include <windows.h>
#include <psapi.h>
#include <userenv.h>
#include <algorithm>
#include <cmath>
#include <atomic>
#include <string>
#include <vector>

namespace web {
namespace {
// One inherited, anonymous mapping per navigation. No profile, filesystem
// handles or URLs on the command line. Only the broker owns the job.
struct Channel {
    DWORD version;
    std::uint64_t tab;
    wchar_t url[32768];
    HANDLE changed;
    LONG progress;
    bool network;
    float density;
    float viewportWidth,viewportHeight;
    LONG viewportSequence;
    // The renderer receives bytes, never a network or storage handle.
    wchar_t mime[512];
    LONG inputSize,ready,iconSize,iconReady;
    LONG stylesReady;
    unsigned sheetSizes[sheetLimit];
    wchar_t sheetUrls[sheetLimit][4097];
    char input[resourceBuffer];
    Packet output;
    std::uint32_t pixels[iconSide*iconSide];
    alignas(8) LONG64 requests,allowed,denied,granted;
};
// An ephemeral profile unique to this renderer. No network or device capabilities.
struct Sandbox {
    SECURITY_CAPABILITIES caps{};
    wchar_t name[64]{};
    ~Sandbox(){
        if(caps.AppContainerSid){
            FreeSid(caps.AppContainerSid);
            DeleteAppContainerProfile(name);
        }
    }
    bool create(){
        GUID id{};
        if(FAILED(CoCreateGuid(&id)))return false;
        swprintf(name,64,L"NanoByte.Tab.%08lx%04x%04x%08lx",id.Data1,id.Data2,id.Data3,GetCurrentProcessId());
        return SUCCEEDED(CreateAppContainerProfile(name,name,name,nullptr,0,&caps.AppContainerSid));
    }
    bool verify(HANDLE process) const {
        HANDLE token=nullptr;
        if(!OpenProcessToken(process,TOKEN_QUERY,&token))return false;
        DWORD isolated=0,n=0;
        alignas(void*) BYTE info[sizeof(TOKEN_APPCONTAINER_INFORMATION)+SECURITY_MAX_SID_SIZE]{};
        auto app=reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(info);
        bool ok=GetTokenInformation(token,TokenIsAppContainer,&isolated,sizeof(isolated),&n)&&isolated&&
          GetTokenInformation(token,TokenAppContainerSid,info,sizeof(info),&n)&&app->TokenAppContainer&&
          EqualSid(app->TokenAppContainer,caps.AppContainerSid);
        CloseHandle(token);
        return ok;
    }
};
struct Process final : Worker {
    explicit Process(bool network):parsesDocuments(network){}
    const bool parsesDocuments;
    Sandbox sandbox;
    HANDLE process=nullptr,job=nullptr,changed=nullptr;
    Channel* data=nullptr;
    ~Process(){
        if(job) CloseHandle(job);
        if(changed) CloseHandle(changed);
        if(process){
            WaitForSingleObject(process,250);
            CloseHandle(process);
        }
        if(data) UnmapViewOfFile(data);
    }
    bool inBackground=false;
    void setViewport(float density,float viewportWidth,float viewportHeight) override {
        if(!parsesDocuments||!data)return;
        density=std::isfinite(density)?std::clamp(density,.25f,16.f):1.f;
        viewportWidth=std::isfinite(viewportWidth)?std::clamp(viewportWidth,1.f,32768.f):1280.f;
        viewportHeight=std::isfinite(viewportHeight)?std::clamp(viewportHeight,1.f,32768.f):720.f;
        if(std::abs(data->density-density)<.001f&&std::abs(data->viewportWidth-viewportWidth)<.25f&&
           std::abs(data->viewportHeight-viewportHeight)<.25f)return;
        data->density=density;
        data->viewportWidth=viewportWidth;
        data->viewportHeight=viewportHeight;
        InterlockedIncrement(&data->viewportSequence);
        SetEvent(changed);
    }
    void background(bool enabled) override {
        if(enabled==inBackground)return;
        inBackground=enabled;
        SetPriorityClass(process,enabled?BELOW_NORMAL_PRIORITY_CLASS:NORMAL_PRIORITY_CLASS);
        // Document parsing has no CPU quota, including in background tabs.
        if(parsesDocuments)return;
        JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
        if(enabled){
            rate.ControlFlags=JOB_OBJECT_CPU_RATE_CONTROL_ENABLE|JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
            rate.CpuRate=200; // 2% per background offline simulator
        }
        if(!SetInformationJobObject(job,JobObjectCpuRateControlInformation,&rate,sizeof(rate))&&!enabled){
            rate.ControlFlags=JOB_OBJECT_CPU_RATE_CONTROL_ENABLE|JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
            rate.CpuRate=10000;
            SetInformationJobObject(job,JobObjectCpuRateControlInformation,&rate,sizeof(rate));
        }
    }
    unsigned cpuLimit() const override {
        JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
        if(!QueryInformationJobObject(job,JobObjectCpuRateControlInformation,&rate,sizeof(rate),nullptr)||
           !(rate.ControlFlags&JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP))return 0;
        return rate.CpuRate<10000?rate.CpuRate/100:0;
    }
    size_t sent=0;
    bool submit(std::string_view bytes,std::wstring_view url,std::wstring_view mime,bool final) override {
        if(bytes.size()<sent||bytes.size()>sizeof(data->input)||url.size()>=std::size(data->url))return false;
        if(!sent){
            std::copy(url.begin(),url.end(),data->url);
            std::copy_n(mime.data(),std::min(mime.size(),std::size(data->mime)-1),data->mime);
        }
        if(bytes.size()>sent)memcpy(data->input+sent,bytes.data()+sent,bytes.size()-sent);
        sent=bytes.size();
        InterlockedExchange(&data->inputSize,final?-LONG(sent+1):LONG(sent));
        return SetEvent(changed);
    }
    bool collect(Document& doc) override {
        if(!InterlockedCompareExchange(&data->ready,0,0))return false;
        auto& packet=data->output;
        Meta meta=packet.meta;
        if(meta.count>itemLimit||meta.used>charLimit||meta.pendingStyles>sheetLimit||meta.styleRound>=sheetSourceLimit||meta.styleBytesLeft>stylesheetBudget||meta.domCount>domNodeLimit||meta.fontCount>fontFaceLimit){
            TerminateProcess(process,6);
            return false;
        }
        // Resolve links from records already copied into private memory. Numeric
        // IDs describe identity, not the current order of nodes in the tree.
        doc.domNodes.assign(size_t(meta.domCount)+1,{});
        for(unsigned i=0;i<meta.domCount;++i){
            auto node=packet.domNodes[i];
            if(!node.id||node.id>domNodeLimit||node.kind>DomNodeKind::Other||doc.domNode(node.id)||
               (i==0?(node.parent||node.previousSibling):!doc.domNode(node.parent))){
                TerminateProcess(process,6);
                return false;
            }
            if(node.parent){
                auto previous=doc.domNode(node.previousSibling);
                if(node.previousSibling&&(!previous||previous->parent!=node.parent)){
                    TerminateProcess(process,6);
                    return false;
                }
                auto& link=previous?doc.domNodes[node.previousSibling].nextSibling:doc.domNodes[node.parent].firstChild;
                if(link){TerminateProcess(process,6);return false;}
                link=node.id;
            }
            node.firstChild=node.nextSibling=0;
            if(node.id>=doc.domNodes.size())doc.domNodes.resize(size_t(node.id)+1);
            doc.domNodes[node.id]=node;
        }
        doc.meta=meta;
        doc.text.assign(packet.text,meta.used);
        doc.items.assign(packet.items,packet.items+meta.count);
        doc.fontFaces.assign(packet.fonts,packet.fonts+meta.fontCount);
        InterlockedExchange(&data->ready,0);
        SetEvent(changed);
        auto validFontFace=[&](const FontFaceRule& face){
            if(face.sourceCount>fontSourceLimit||!face.sourceCount||face.rangeCount>fontRangeLimit||
               face.style>FontStyle::Oblique||face.display>FontDisplay::Optional||
               face.minWeight<1||face.maxWeight>999||face.minWeight>face.maxWeight||
               face.minStretch<1||face.maxStretch>9||face.minStretch>face.maxStretch||
               doc.read(face.family).empty()||face.family.length>128)return false;
            for(unsigned i=0;i<face.sourceCount;++i)
                if(face.sources[i].format>FontContainer::OpenType||face.sources[i].url.length>4096||
                   doc.read(face.sources[i].url).empty())return false;
            for(unsigned i=0;i<face.rangeCount;++i)
                if(face.ranges[i].first>face.ranges[i].last||face.ranges[i].last>0x10ffff)return false;
            return true;
        };
        std::erase_if(doc.fontFaces,[&](const FontFaceRule& face){return !validFontFace(face);});
        doc.title=doc.read(meta.title).substr(0,512);
        if(meta.icon.length<=4096)doc.icon=doc.read(meta.icon);
        for(auto& c:doc.title)if(c<32||(c>=0x202a&&c<=0x202e))c=L' ';
        for(auto& item:doc.items){
            if(item.kind>Kind::TableColumn)item.kind=Kind::Text;
            if(item.domNodeId>domNodeLimit)item.domNodeId=0;
            if(item.parentDomNodeId>domNodeLimit)item.parentDomNodeId=0;
            item.opacity=std::isfinite(item.opacity)?std::clamp(item.opacity,0.f,1.f):1.f;
            auto sanitizeShadows=[](auto& shadows,unsigned& count){
                count=std::min(count,boxShadowLimit);
                auto clampLength=[](float value){return std::isfinite(value)?std::clamp(value,-256.f,256.f):0.f;};
                for(unsigned index=0;index<count;++index){
                    auto& shadow=shadows[index];
                    shadow.x=clampLength(shadow.x);
                    shadow.y=clampLength(shadow.y);
                    shadow.blur=std::max(0.f,clampLength(shadow.blur));
                    shadow.spread=clampLength(shadow.spread);
                }
            };
            sanitizeShadows(item.shadows,item.shadowCount);
            sanitizeShadows(item.textShadows,item.textShadowCount);
            if(item.outline.style>Outline::Style::Double)item.outline.style=Outline::Style::None;
            item.outline.width=std::isfinite(item.outline.width)?std::clamp(item.outline.width,0.f,256.f):0.f;
            item.outline.offset=std::isfinite(item.outline.offset)?std::clamp(item.outline.offset,-256.f,256.f):0.f;
            if(item.wordBreak>WordBreak::BreakWord)item.wordBreak=WordBreak::Normal;
            if(item.overflowWrap>OverflowWrap::BreakWord)item.overflowWrap=OverflowWrap::Normal;
            item.aspectRatio=std::isfinite(item.aspectRatio)?std::clamp(item.aspectRatio,0.f,1e6f):0.f;
            if(item.overflowX>OverflowMode::Scroll)item.overflowX=OverflowMode::Visible;
            if(item.overflowY>OverflowMode::Scroll)item.overflowY=OverflowMode::Visible;
            if(item.overscrollX>OverscrollBehavior::None)item.overscrollX=OverscrollBehavior::Auto;
            if(item.overscrollY>OverscrollBehavior::None)item.overscrollY=OverscrollBehavior::Auto;
            if(item.scrollbarWidth>ScrollbarWidth::None)item.scrollbarWidth=ScrollbarWidth::Auto;
            if(item.cursor>CursorStyle::ResizeNorthWest)item.cursor=CursorStyle::Auto;
            if(item.userSelect>UserSelect::All)item.userSelect=UserSelect::Auto;
            if(item.selectionGroup>domNodeLimit)item.selectionGroup=0;
            if(item.accentMode>AccentMode::CurrentColor)item.accentMode=AccentMode::Auto;
            item.size=std::clamp(item.size,6,128);
            item.columnSpan=std::clamp(item.columnSpan,1u,64u);
            item.rowSpan=std::min(item.rowSpan,65534u);
            if(item.linkId>domNodeLimit)item.linkId=0;
            if(item.marker.length>markerTextLimit||item.marker.start>meta.used||item.marker.length>meta.used-item.marker.start)item.marker={};
            if(item.link.start>meta.used||item.link.length>meta.used-item.link.start)item.link={};
            if(item.elementId.start>meta.used||item.elementId.length>meta.used-item.elementId.start)item.elementId={};
            if(item.labelFor.start>meta.used||item.labelFor.length>meta.used-item.labelFor.start)item.labelFor={};
            for(auto* value:{&item.minValue,&item.maxValue,&item.stepValue})
                if(value->start>meta.used||value->length>meta.used-value->start)*value={};
            for(auto* value:{&item.image,&item.imageAlt,&item.backgroundImage,&item.listStyleImage})
                if(value->start>meta.used||value->length>meta.used-value->start)*value={};
            if(item.control>Control::Color)item.control=Control::None;
            if(item.formEncoding>FormEncoding::Multipart)item.formEncoding=FormEncoding::Url;
            if(item.control!=Control::Button||!item.domNodeId||(item.flags&(Submit|Reset)))item.fileInput=false;
            if(item.textType>TextType::LocalDateTime)item.textType=TextType::Plain;
            if(item.objectFit>ObjectFit::ScaleDown)item.objectFit=ObjectFit::Fill;
            if(!std::isfinite(item.objectPositionX)||std::abs(item.objectPositionX)>10)item.objectPositionX=.5f;
            if(!std::isfinite(item.objectPositionY)||std::abs(item.objectPositionY)>10)item.objectPositionY=.5f;
            if(!std::isfinite(item.objectOffsetX)||std::abs(item.objectOffsetX)>8192)item.objectOffsetX=0.f;
            if(!std::isfinite(item.objectOffsetY)||std::abs(item.objectOffsetY)>8192)item.objectOffsetY=0.f;
            if(!std::isfinite(item.radialCenterX)||std::abs(item.radialCenterX)>10)item.radialCenterX=.5f;
            if(!std::isfinite(item.radialCenterY)||std::abs(item.radialCenterY)>10)item.radialCenterY=.5f;
            if(!std::isfinite(item.radialOffsetX)||std::abs(item.radialOffsetX)>8192)item.radialOffsetX=0.f;
            if(!std::isfinite(item.radialOffsetY)||std::abs(item.radialOffsetY)>8192)item.radialOffsetY=0.f;
            if(!std::isfinite(item.radialRadiusX)||item.radialRadiusX<0||item.radialRadiusX>8192)item.radialRadiusX=0.f;
            if(!std::isfinite(item.radialRadiusY)||item.radialRadiusY<0||item.radialRadiusY>8192)item.radialRadiusY=0.f;
            if(item.backgroundSize>BackgroundSize::Explicit)item.backgroundSize=BackgroundSize::Auto;
            if(item.backgroundOrigin>BackgroundBox::Content)item.backgroundOrigin=BackgroundBox::Padding;
            if(item.backgroundClip>BackgroundBox::Content)item.backgroundClip=BackgroundBox::Border;
            if(item.backgroundAttachment>BackgroundAttachment::Local)item.backgroundAttachment=BackgroundAttachment::Scroll;
            const auto repeat=unsigned(item.backgroundRepeat);
            if(repeat>63||std::popcount(repeat&22u)>1||std::popcount(repeat&41u)>1)item.backgroundRepeat=BackgroundRepeat::Both;
            if(item.backgroundKind>BackgroundKind::RadialGradient)item.backgroundKind=BackgroundKind::Solid;
            if(item.gradientDirection>GradientDirection::TopLeft)item.gradientDirection=GradientDirection::Angle;
            item.gradientStopCount=std::clamp(item.gradientStopCount,2u,gradientStopLimit);
            if(!std::isfinite(item.gradientAngle)||item.gradientAngle<0||item.gradientAngle>=360)item.gradientAngle=180.f;
            float previous=0.f;
            for(unsigned i=0;i<item.gradientStopCount;++i){
                auto& position=item.gradientPositions[i];
                if(!std::isfinite(position))position=i?previous:0.f;
                position=std::max(previous,std::clamp(position,0.f,1.f));
                previous=position;
            }
            if(!std::isfinite(item.backgroundPositionX)||std::abs(item.backgroundPositionX)>10)item.backgroundPositionX=0.f;
            if(!std::isfinite(item.backgroundPositionY)||std::abs(item.backgroundPositionY)>10)item.backgroundPositionY=0.f;
            if(!std::isfinite(item.backgroundOffsetX)||std::abs(item.backgroundOffsetX)>8192)item.backgroundOffsetX=0.f;
            if(!std::isfinite(item.backgroundOffsetY)||std::abs(item.backgroundOffsetY)>8192)item.backgroundOffsetY=0.f;
            if(item.controlId>=itemLimit)item.controlId=0;
            item.minLength=std::min(item.minLength,4096u);
            item.maxLength=std::min(item.maxLength,4096u);
            auto validLength=[](BoxLength& length,float minimum){
                if(!std::isfinite(length.value)||length.unit>SizeUnit::Calculated||length.intrinsic>IntrinsicSize::Fit){length={};return;}
                auto coefficient=[](float n){return std::isfinite(n)?std::clamp(n,-8192.f,8192.f):0.f;};
                length.value=std::clamp(length.value,length.unit==SizeUnit::Calculated?-8192.f:minimum,8192.f);
                length.percent=coefficient(length.percent);
                length.vw=coefficient(length.vw);
                length.vh=coefficient(length.vh);
            };
            validLength(item.scrollMarginTop,-8192.f);
            validLength(item.tabStopLength,0.f);
            validLength(item.decorationThickness,0.f);
            if(item.decorationStyle>DecorationStyle::Wavy)item.decorationStyle=DecorationStyle::Solid;
            validLength(item.underlineOffset,-8192.f);
            validLength(item.tableSpacingX,0.f);
            validLength(item.tableSpacingY,0.f);
            item.tabSpaceCount=std::isfinite(item.tabSpaceCount)?std::clamp(item.tabSpaceCount,0.f,1024.f):8.f;
            validLength(item.scrollPaddingTop,0.f);
            for(auto* size:{&item.width,&item.height,&item.minWidth,&item.maxWidth,&item.minHeight,&item.maxHeight}){
                validLength(*size,0.f);
            }
            for(auto* size:{&item.backgroundWidth,&item.backgroundHeight}){
                if(!std::isfinite(size->value)||size->unit>SizeUnit::Percent)*size={};
                else size->value=std::clamp(size->value,0.f,size->unit==SizeUnit::Percent?1000.f:8192.f);
            }
            auto& position=item.position;
            if(position.mode>PositionMode::Sticky)position={};
            position.z=std::clamp(position.z,-1000000,1000000);
            for(auto& length:position.inset){
                validLength(length,-8192.f);
            }
            auto& grid=item.grid;
            if(grid.justifyItems>FlexAlign::Baseline||grid.justifySelf>FlexAlign::Baseline)grid={};
            for(auto* span:{&grid.columns,&grid.rows,&grid.autoColumns,&grid.autoRows,&grid.areas,
                            &grid.area,&grid.columnStart,&grid.columnEnd,&grid.rowStart,&grid.rowEnd})
                if(span->start>meta.used||span->length>meta.used-span->start||span->length>1024)*span={};
            auto& flex=item.flex;
            if(flex.direction>FlexDirection::ColumnReverse||flex.wrap>FlexWrap::WrapReverse||
               flex.justify>FlexAlign::Baseline||flex.items>FlexAlign::Baseline||
               flex.content>FlexAlign::Baseline||flex.self>FlexAlign::Baseline)flex={};
            flex.order=std::clamp(flex.order,-100000,100000);
            flex.grow=std::isfinite(flex.grow)?std::clamp(flex.grow,0.f,10000.f):0.f;
            flex.shrink=std::isfinite(flex.shrink)?std::clamp(flex.shrink,0.f,10000.f):1.f;
            for(auto* length:{&flex.basis,&flex.rowGap,&flex.colGap}){
                validLength(*length,0.f);
            }
            item.border=std::clamp(item.border,0,64);
            auto edge=[&](BoxLength& length,float minimum){validLength(length,minimum);};
            if(item.inlineAlign>InlineAlign::Bottom)item.inlineAlign=InlineAlign::Baseline;
            edge(item.inlineOffset,-8192.f);
            for(auto& length:item.margin)edge(length,-8192.f);
            for(auto& length:item.padding)edge(length,0.f);
        }
        doc.linkItemsByNode.clear();
        doc.linkItemsByNode.reserve(doc.items.size());
        for(unsigned i=0;i<doc.items.size();++i)
            if(doc.items[i].domNodeId&&doc.items[i].link.length)
                doc.linkItemsByNode.try_emplace(doc.items[i].domNodeId,i);
        return true;
    }
    // Reuse the input buffer after EOF. The stylesheet deadline and the
    // network producer can race, but only one may publish.
    void submitStyles(const Sheets& sheets) override {
        size_t used=0;
        for(unsigned i=0;i<sheetLimit;++i){
            const auto& sheet=sheets[i];
            auto size=sheet.bytes.size()<=sheetBytes&&sheet.bytes.size()<=stylesheetBudget-used&&
                      sheet.finalUrl.size()<=4096?unsigned(sheet.bytes.size()):0;
            data->sheetUrls[i][0]=0;
            if(size)std::copy_n(sheet.finalUrl.c_str(),sheet.finalUrl.size()+1,data->sheetUrls[i]);
            data->sheetSizes[i]=size;
            if(size)memcpy(data->input+used,sheet.bytes.data(),size);
            used+=size;
        }
        InterlockedExchange(&data->stylesReady,1);
        SetEvent(changed);
    }
    bool submitIcon(std::string_view bytes) override {
        if(bytes.empty()||bytes.size()>sizeof(data->input)){
            InterlockedExchange(&data->iconReady,-1);
            return false;
        }
        memcpy(data->input,bytes.data(),bytes.size());
        InterlockedExchange(&data->iconSize,LONG(bytes.size()));
        return SetEvent(changed);
    }
    bool collectIcon(std::vector<std::uint32_t>& pixels) override {
        auto status=InterlockedCompareExchange(&data->iconReady,0,0);
        if(!status)return false;
        if(status>0)pixels.assign(std::begin(data->pixels),std::end(data->pixels));
        return true;
    }
    bool alive() const override {
        return WaitForSingleObject(process,0)==WAIT_TIMEOUT;
    }
    unsigned pid() const override { return GetProcessId(process); }
    size_t committed() const override {
        PROCESS_MEMORY_COUNTERS_EX m{};
        return GetProcessMemoryInfo(process,(PROCESS_MEMORY_COUNTERS*)&m,sizeof(m))?m.PrivateUsage:0;
    }
    unsigned progress() const override {return std::clamp<LONG>(InterlockedCompareExchange(&data->progress,0,0),0,1000);}
    std::uint64_t requested() const override {return InterlockedCompareExchange64(&data->requests,0,0);}
    bool granted(int kind) const override {
        return kind>=0&&kind<40&&(InterlockedCompareExchange64(&data->granted,0,0)&(1LL<<kind));
    }
    void answer(int kind,bool allow) override {
        if(kind<0||kind>=40) return;
        LONG64 bit=1LL<<kind;
        InterlockedAnd64(allow?&data->denied:&data->allowed,~bit);
        InterlockedOr64(allow?&data->allowed:&data->denied,bit);
        SetEvent(changed);
    }
};
}
std::shared_ptr<Worker> launch(std::uint64_t tab,std::wstring_view url,bool network,float density,float viewportWidth,float viewportHeight){
    if(!tab||url.empty()||url.size()>=32768) return {};
    auto p=std::make_shared<Process>(network);
    p->job=CreateJobObject(nullptr,nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE|JOB_OBJECT_LIMIT_PROCESS_MEMORY|JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limits.BasicLimitInformation.ActiveProcessLimit=1;
    limits.ProcessMemoryLimit=budget::worker*budget::MiB;
    if(!p->job||!SetInformationJobObject(p->job,JobObjectExtendedLimitInformation,&limits,sizeof(limits))) return {};
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    p->changed=CreateEvent(&sa,FALSE,FALSE,nullptr);
    if(!p->changed) return {};
    auto h=CreateFileMapping(INVALID_HANDLE_VALUE,&sa,PAGE_READWRITE,0,sizeof(Channel),nullptr);
    if(!h) return {};
    p->data=(Channel*)MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(Channel));
    if(!p->data){CloseHandle(h);return {};}
    HANDLE handles[]={h,p->changed};
    p->data->changed=p->changed;
    p->data->version=78;
    p->data->network=network;
    p->data->density=std::isfinite(density)?std::clamp(density,.25f,16.f):1.f;
    p->data->viewportHeight=std::isfinite(viewportHeight)?std::clamp(viewportHeight,1.f,32768.f):720.f;
    p->data->viewportWidth=std::isfinite(viewportWidth)?std::clamp(viewportWidth,1.f,32768.f):1280.f;
    p->data->tab=tab;
    if(!network)std::copy(url.begin(),url.end(),p->data->url);
    wchar_t exe[32768]{};
    GetModuleFileName(nullptr,exe,std::size(exe));
    auto cmd=L"\""+std::wstring(exe)+L"\" --engine="+std::to_wstring((UINT_PTR)h);
    auto& sandbox=p->sandbox;
    if(!sandbox.create()){CloseHandle(h);return {};}
    // Do not leak credentials or other application environment to the sandbox.
    wchar_t root[MAX_PATH]{};
    auto len=GetWindowsDirectory(root,MAX_PATH);
    if(!len||len>=MAX_PATH){CloseHandle(h);return {};}
    std::wstring environment;
    for(auto key:{L"ALLUSERSPROFILE",L"APPDATA",L"LOCALAPPDATA",L"ProgramData",L"ProgramFiles",
                  L"SystemDrive",L"SystemRoot",L"TEMP",L"TMP",L"USERPROFILE",L"windir"}){
        if(auto value=_wgetenv(key)){
            environment.append(key).append(L"=").append(value);
            environment.push_back(0);
        }
    }
    STARTUPINFOEX si{};
    si.StartupInfo.cb=sizeof(si);
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,2,0,&size);
    std::vector<BYTE> storage(size);
    si.lpAttributeList=(LPPROC_THREAD_ATTRIBUTE_LIST)storage.data();
    PROCESS_INFORMATION pi{};
    if(InitializeProcThreadAttributeList(si.lpAttributeList,2,0,&size)){
        if(UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,
                                     &sandbox.caps,sizeof(sandbox.caps),nullptr,nullptr)&&
           UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr))
            CreateProcess(exe,cmd.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|CREATE_NO_WINDOW,
                          environment.data(),root,&si.StartupInfo,&pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    CloseHandle(h);
    if(!pi.hProcess) return {};
    p->process=pi.hProcess;
    bool ok=sandbox.verify(pi.hProcess)&&AssignProcessToJobObject(p->job,pi.hProcess)&&ResumeThread(pi.hThread)!=DWORD(-1);
    CloseHandle(pi.hThread);
    if(!ok){TerminateProcess(pi.hProcess,1);return {};}
    return p;
}
int runWorker(const wchar_t* args){
    auto h=(HANDLE)(UINT_PTR)wcstoull(args,nullptr,10);
    auto c=(Channel*)MapViewOfFile(h,FILE_MAP_WRITE,0,0,sizeof(Channel));
    if(!c) return 2;
    CloseHandle(h);
    if(c->version!=78||!c->tab||c->url[32767]||!std::isfinite(c->density)||c->density<.25f||c->density>16.f||
       !std::isfinite(c->viewportWidth)||c->viewportWidth<1.f||c->viewportWidth>32768.f||
       !std::isfinite(c->viewportHeight)||c->viewportHeight<1.f||c->viewportHeight>32768.f) return 3;
    if(c->network)try{
        std::unique_ptr<Parser> parser;
        size_t consumed=0;
        bool complete=false,pending=false;
        LONG viewportApplied=0;
        ULONGLONG published=0;
        for(;;){
            bool deferred=pending&&!InterlockedCompareExchange(&c->ready,0,0);
            DWORD timeout=deferred?100:INFINITE;
#ifdef BROWSER_SMOKE_TEST
            if(parser&&published&&!pending)timeout=std::min<DWORD>(timeout,parser->taskDelay());
#endif
            auto wait=WaitForSingleObject(c->changed,timeout);
            if(wait!=WAIT_OBJECT_0&&wait!=WAIT_TIMEOUT)return 5;
            auto size=InterlockedCompareExchange(&c->inputSize,0,0);
            if(size&&!complete){
                bool final=size<0;
                auto length=final?size_t(-1LL-size):size_t(size);
                if(length>sizeof(c->input)||length<consumed)return 6;
                if(!parser)parser=std::make_unique<Parser>(c->url,c->mime,c->density,c->viewportWidth,c->viewportHeight);
                if(final||length>consumed){
                    pending=parser->feed({c->input+consumed,length-consumed},final);
                    complete=final;
                    consumed=length;
                }
            }
            if(complete&&InterlockedExchange(&c->stylesReady,0)){
                Sheets sheets;
                size_t used=0;
                for(unsigned i=0;i<sheetLimit;++i){
                    auto n=c->sheetSizes[i];
                    if(n>sheetBytes||n>stylesheetBudget-used)return 6;
                    sheets[i].bytes.assign(c->input+used,n);
                    sheets[i].finalUrl.assign(c->sheetUrls[i],wcsnlen(c->sheetUrls[i],4096));
                    used+=n;
                }
                parser->apply(sheets);
                pending=true;
            }
#ifdef BROWSER_SMOKE_TEST
            if(parser&&published&&!pending&&parser->taskDelay()==0)pending=parser->runTask();
#endif
            auto viewportSequence=InterlockedCompareExchange(&c->viewportSequence,0,0);
            if(parser&&viewportSequence!=viewportApplied){
                parser->setViewport(c->density,c->viewportWidth,c->viewportHeight);
                viewportApplied=viewportSequence;
                pending=true;
            }
            if(pending&&!InterlockedCompareExchange(&c->ready,0,0)&&
               (complete||!published||GetTickCount64()-published>=100)){
                parser->snapshot(c->output);
                pending=false;
                published=GetTickCount64();
                InterlockedExchange(&c->ready,1);
            }
            auto icon=InterlockedExchange(&c->iconSize,0);
            if(complete&&icon>0&&size_t(icon)<=sizeof(c->input))
                InterlockedExchange(&c->iconReady,decodeIcon(c->input,icon,c->pixels)?1:-1);
        }
    }catch(...){return 7;}
    std::wstring_view url(c->url);
    auto pos=url.find(L"://");
    auto host=url.substr(pos==url.npos?0:pos+3);
    std::wstring name(host.substr(0,host.find_first_of(L"/?#")));
    for(auto& ch:name) ch=towlower(ch);
    InterlockedExchange64(&c->requests,name==L"meet.test"?3:name==L"push.test"?4:name==L"maps.test"?8:0);
    // Offline backend, no network or device access. Park after loading.
    auto request=offlineEngine().navigate(url,true,GetTickCount64());
    if(!request) return 4;
    auto applyPermissions=[&]{
        auto allow=InterlockedCompareExchange64(&c->allowed,0,0);
        auto deny=InterlockedCompareExchange64(&c->denied,0,0);
        InterlockedExchange64(&c->granted,c->requests&allow&~deny);
    };
    for(;;){
        auto progress=LONG(1000*request->progress(GetTickCount64()));
        InterlockedExchange(&c->progress,progress);
        if(progress>=1000) break;
        if(WaitForSingleObject(c->changed,30)==WAIT_OBJECT_0) applyPermissions();
    }
    while(WaitForSingleObject(c->changed,INFINITE)==WAIT_OBJECT_0) applyPermissions();
    return 0;
}
}
