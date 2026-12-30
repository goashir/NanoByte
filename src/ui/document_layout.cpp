#include "document_layout.h"
#include "document_graphics.h"
#include <algorithm>
#include <atomic>
#include <climits>
#include <limits>
#include <cmath>
#include <unordered_set>

namespace web {
namespace {
struct Frame {
    float x,width;
    size_t box;
    const Item* style;
    float contentHeight=-1,minHeight=0,maxHeight=1e9f,verticalEdges=0;
    unsigned columns=0,nextColumn=0;
    bool tableRtl=false;
    float rowTop=0,rowBottom=0;
    std::vector<size_t> cells{};
    float bottom=-std::numeric_limits<float>::infinity();
    size_t firstCharacter=0;
};
std::vector<unsigned> tableColumns(const Document& doc){
    struct Scope {size_t table;unsigned slots;bool row;};
    const auto noTable=doc.items.size();
    std::vector<unsigned> columns(doc.items.size());
    std::vector<Scope> stack{{noTable,0,false}};
    for(size_t i=0;i<doc.items.size();++i){
        const auto& item=doc.items[i];
        if(item.kind==Kind::Close){
            if(stack.size()>1)stack.pop_back();
        }else if(item.kind==Kind::Open){
            auto& parent=stack.back();
            if((item.flags&TableCell)&&parent.row&&parent.table!=noTable){
                parent.slots+=item.columnSpan;
                columns[parent.table]=std::max(columns[parent.table],parent.slots);
            }
            stack.push_back({item.flags&Table?i:parent.table,0,bool(item.flags&TableRow)});
        }
    }
    return columns;
}
float resolve(BoxLength length,float basis,float viewportWidth,float viewportHeight,float fallback){
    float value=length.value;
    switch(length.unit){
    case SizeUnit::Auto:return fallback;
    case SizeUnit::Pixels:break;
    case SizeUnit::Percent:if(basis<0)return fallback;value*=basis/100;break;
    case SizeUnit::ViewWidth:value*=viewportWidth/100;break;
    case SizeUnit::ViewHeight:value*=viewportHeight/100;break;
    }
    return std::clamp(value,0.f,8192.f);
}
bool firstStrongRtl(std::wstring_view text,bool inherited){
    WORD types[128];
    while(!text.empty()){
        int n=int(std::min<size_t>(text.size(),std::size(types)));
        if(!GetStringTypeW(CT_CTYPE2,text.data(),n,types))break;
        for(int i=0;i<n;++i){
            if(types[i]==C2_RIGHTTOLEFT)return true;
            if(types[i]==C2_LEFTTORIGHT)return false;
        }
        text.remove_prefix(n);
    }
    return inherited;
}
std::wstring mapCase(std::wstring_view text,DWORD flags){
    if(text.empty()||text.size()>INT_MAX)return std::wstring(text);
    constexpr DWORD casing=LCMAP_LINGUISTIC_CASING;
    int needed=LCMapStringEx(LOCALE_NAME_INVARIANT,flags|casing,text.data(),int(text.size()),nullptr,0,nullptr,nullptr,0);
    if(needed<=0)return std::wstring(text);
    std::wstring result(size_t(needed),L'\0');
    int written=LCMapStringEx(LOCALE_NAME_INVARIANT,flags|casing,text.data(),int(text.size()),result.data(),needed,nullptr,nullptr,0);
    if(written<=0)return std::wstring(text);
    result.resize(size_t(written));
    return result;
}
std::wstring capitalizeText(std::wstring_view text){
    if(text.empty()||text.size()>INT_MAX)return std::wstring(text);
    std::vector<WORD> types(text.size());
    std::vector<WORD> marks(text.size());
    if(!GetStringTypeW(CT_CTYPE1,text.data(),int(text.size()),types.data()))return std::wstring(text);
    if(!GetStringTypeW(CT_CTYPE3,text.data(),int(text.size()),marks.data()))return std::wstring(text);
    std::wstring result;
    result.reserve(text.size());
    bool wordStart=true;
    for(size_t i=0;i<text.size();++i){
        WORD type=types[i];
        if(type&(C1_ALPHA|C1_DIGIT)){
            if(wordStart)result+=mapCase(text.substr(i,1),LCMAP_UPPERCASE);
            else result.push_back(text[i]);
            wordStart=false;
        }else{
            result.push_back(text[i]);
            if(!(marks[i]&(C3_NONSPACING|C3_DIACRITIC|C3_VOWELMARK|C3_LEXICAL)))wordStart=true;
        }
    }
    return result;
}
std::wstring transformedText(std::wstring text,TextTransform transform){
    if(transform==TextTransform::Uppercase)return mapCase(text,LCMAP_UPPERCASE);
    if(transform==TextTransform::Lowercase)return mapCase(text,LCMAP_LOWERCASE);
    if(transform==TextTransform::Capitalize)return capitalizeText(text);
    return text;
}

class ImageInlineObject final : public IDWriteInlineObject {
    std::atomic<ULONG> references{1};
    DWRITE_INLINE_OBJECT_METRICS metrics{};
public:
    ImageInlineObject(float width,float height,float baseline){
        metrics={std::max(0.f,width),std::max(0.f,height),std::clamp(baseline,0.f,std::max(0.f,height)),FALSE};
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** output) override{
        if(!output)return E_POINTER;
        *output=nullptr;
        if(IsEqualIID(id,IID_IUnknown)||IsEqualIID(id,__uuidof(IDWriteInlineObject))){
            *output=static_cast<IDWriteInlineObject*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return references.fetch_add(1,std::memory_order_relaxed)+1;}
    ULONG STDMETHODCALLTYPE Release() override{
        auto count=references.fetch_sub(1,std::memory_order_acq_rel)-1;
        if(!count)delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE Draw(void*,IDWriteTextRenderer*,FLOAT,FLOAT,BOOL,BOOL,IUnknown*) override{return S_OK;}
    HRESULT STDMETHODCALLTYPE GetMetrics(DWRITE_INLINE_OBJECT_METRICS* value) override{
        if(!value)return E_POINTER;
        *value=metrics;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOverhangMetrics(DWRITE_OVERHANG_METRICS* value) override{
        if(!value)return E_POINTER;
        *value={};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBreakConditions(DWRITE_BREAK_CONDITION* before,DWRITE_BREAK_CONDITION* after) override{
        if(!before||!after)return E_POINTER;
        *before=DWRITE_BREAK_CONDITION_CAN_BREAK;
        *after=DWRITE_BREAK_CONDITION_CAN_BREAK;
        return S_OK;
    }
};
} // namespace

std::wstring displayText(const Document& doc,const Item& item){
    auto value=doc.read(item.text);
    std::wstring result;
    if(item.control==Control::Select&&!(item.flags&SelectOption)){
        if(item.flags&Multiple){
            bool first=true;
            for(const auto& option:doc.items){
                if(option.control!=Control::Select||!(option.flags&SelectOption)||
                   option.controlId!=item.controlId||!(option.flags&Checked))continue;
                if(!first)result+=L", ";
                result+=doc.read(option.text);
                first=false;
                if(result.size()>512){result.resize(509);result+=L"...";break;}
            }
        }else{
            auto current=doc.formSelections.find(item.domNodeId);
            bool found=false;
            if(current!=doc.formSelections.end())for(const auto& option:doc.items)
                if(option.domNodeId==current->second&&option.control==Control::Select&&
                   (option.flags&SelectOption)&&option.controlId==item.controlId){
                    result=doc.read(option.text);
                    found=true;
                    break;
                }
            if(!found)result=value;
        }
    }else if(item.control!=Control::Text)result=value;
    else if(auto current=doc.formValues.find(item.domNodeId);current==doc.formValues.end())result=value;
    else if(item.flags&Password)result.assign(current->second.size(),L'\u2022');
    else if(current->second.empty()&&(item.flags&Placeholder)&&item.controlId<doc.items.size())
        result=doc.read(doc.items[item.controlId].placeholder);
    else result=current->second;
    return transformedText(std::move(result),item.textTransform);
}

void Layout::indexOverflowClips(){
    overflowClips.clear();
    for(const auto& box:boxes)if(box.style->overflowClip&&box.style->domNodeId){
        const float edge=std::max(0.f,float(box.style->border));
        overflowClips.try_emplace(box.style->domNodeId,D2D1::RectF(
            box.x+edge,box.y+edge,std::max(box.x+edge,box.x+box.width-edge),
            std::max(box.y+edge,box.y+box.height-edge)));
    }
}

std::optional<D2D1_RECT_F> Layout::clipBounds(const Document& doc,DomNodeId id,bool includeSelf) const{
    std::optional<D2D1_RECT_F> result;
    auto node=doc.domNode(id);
    if(!node)return result;
    auto current=includeSelf?id:node->parent;
    for(unsigned depth=0;current&&depth<=domDepthLimit;++depth){
        if(auto clip=overflowClips.find(current);clip!=overflowClips.end()){
            if(!result)result=clip->second;
            else{
                result->left=std::max(result->left,clip->second.left);
                result->top=std::max(result->top,clip->second.top);
                result->right=std::max(result->left,std::min(result->right,clip->second.right));
                result->bottom=std::max(result->top,std::min(result->bottom,clip->second.bottom));
            }
        }
        auto parent=doc.domNode(current);
        if(!parent)break;
        current=parent->parent;
    }
    return result;
}

bool Layout::pointVisible(const Document& doc,DomNodeId id,float x,float y,bool includeSelf) const{
    auto clip=clipBounds(doc,id,includeSelf);
    return !clip||(x>=clip->left&&x<clip->right&&y>=clip->top&&y<clip->bottom);
}


void Layout::build(const Document& doc,float available,float visibleHeight,float factor,const Document* previous,
                   const Layout* local){
    if(local)previous=&doc;
    auto& graphics=documentGraphics();
    width=available;viewportHeight=visibleHeight;scale=factor;generation=graphics.generation;
    if(!graphics.documentFormat){
        if(FAILED(graphics.write->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,16,L"fa-IR",&graphics.documentFormat)))return;
        graphics.documentFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    }
    auto format=graphics.documentFormat.Get();
    if(doc.meta.limited)truncated=graphics.documentFormat;
    std::vector<unsigned> columnsByItem;
    std::vector<Frame> stack{{0,width,0,nullptr}};
    float y=0,extent=0;
    std::wstring text;
    std::vector<Run> spans;
    constexpr unsigned appearance=Bold|Italic|Underline|Placeholder;
    auto effectiveColor=[](const Document& owner,const Item& item){
        unsigned color=item.color;
        if((item.flags&Placeholder)&&item.controlId<owner.items.size())
            if(auto value=owner.formValues.find(item.domNodeId);value!=owner.formValues.end()&&!value->second.empty())
                color=owner.items[item.controlId].color;
        return color;
    };
    auto lineKey=[&](const Document& owner,std::wstring_view lineText,float lineWidth,unsigned flags,const std::vector<Run>& runs){
        std::uint64_t hash=0xcbf29ce484222325ull;
        auto mix=[&](std::uint64_t value){hash^=value+0x9e3779b97f4a7c15ull+(hash<<6)+(hash>>2);};
        mix(std::hash<std::wstring_view>{}(lineText));mix(std::hash<float>{}(lineWidth));mix(flags);mix(runs.size());
        for(const auto& run:runs){
            const auto& item=*run.item;
            mix(item.domNodeId);mix(unsigned(item.kind));mix(run.range.startPosition);mix(run.range.length);
            mix(item.size);mix(effectiveColor(owner,item));mix(item.flags&appearance);
            mix(item.strikeThrough);mix(item.overline);
            mix(std::hash<float>{}(item.letterSpacing));
            mix(std::hash<float>{}(item.wordSpacing));
            mix(item.fontWeight);
            mix(item.fontStretch);
            mix(unsigned(item.fontStyle));
            mix(unsigned(item.textTransform));
            mix(unsigned(item.whiteSpace));
            mix(unsigned(item.fontVariantCaps));
            mix(item.fontFeatureOn);mix(item.fontFeatureOff);
            mix(unsigned(item.lineHeightKind));mix(std::hash<float>{}(item.lineHeight));
            mix(std::hash<std::wstring_view>{}(owner.read(item.font)));
        }
        return hash;
    };
    std::unordered_multimap<std::uint64_t,size_t> previousLines;
    std::vector<unsigned char> previousLineUsed;
    if(previous&&previous!=&doc&&!previous->pendingFormReflow&&previous->layout&&
       previous->layout->generation==generation){
        const auto& oldLines=previous->layout->lines;
        previousLines.reserve(oldLines.size());
        previousLineUsed.resize(oldLines.size());
        for(size_t i=0;i<oldLines.size();++i){
            const auto& line=oldLines[i];
            if(std::any_of(line.runs.begin(),line.runs.end(),[](const Run& run){return run.item->kind==Kind::Image;}))continue;
            previousLines.emplace(lineKey(*previous,line.text,line.width,line.alignmentFlags,line.runs),i);
        }
    }
    auto flush=[&]{
        if(text.empty())return;
        auto& frame=stack.back();
        constexpr unsigned alignment=Rtl|AutoDirection|Center|Left|Right|AlignEnd|Justify;
        auto flags=(frame.style?frame.style->flags:spans.front().item->flags)&alignment;
        Line line{frame.x,y,0,frame.width,flags,{},{},{}};
        // Reuse any unchanged shaped line, even after earlier DOM nodes move it.
        bool hasImage=std::any_of(spans.begin(),spans.end(),[](const Run& run){return run.item->kind==Kind::Image;});
        if(!previousLines.empty()&&!hasImage){
            auto key=lineKey(doc,text,frame.width,flags,spans);
            auto [first,last]=previousLines.equal_range(key);
            for(auto candidate=first;candidate!=last;++candidate){
                auto oldIndex=candidate->second;
                if(previousLineUsed[oldIndex])continue;
                const auto& old=previous->layout->lines[oldIndex];
                bool same=old.text==text&&old.width==frame.width&&old.alignmentFlags==flags&&old.runs.size()==spans.size();
                for(size_t i=0;same&&i<spans.size();++i){
                    const auto& oldRun=old.runs[i];
                    const auto& currentRun=spans[i];
                    const auto& a=*oldRun.item;
                    const auto& b=*currentRun.item;
                    same=oldRun.range.startPosition==currentRun.range.startPosition&&
                        oldRun.range.length==currentRun.range.length&&a.domNodeId==b.domNodeId&&
                        a.kind!=Kind::Image&&b.kind!=Kind::Image&&a.kind==b.kind&&a.size==b.size&&
                        effectiveColor(*previous,a)==effectiveColor(doc,b)&&
                        (a.flags&appearance)==(b.flags&appearance)&&
                        a.strikeThrough==b.strikeThrough&&
                        a.overline==b.overline&&
                        a.letterSpacing==b.letterSpacing&&
                        a.wordSpacing==b.wordSpacing&&
                        a.fontWeight==b.fontWeight&&
                        a.fontStretch==b.fontStretch&&
                        a.fontStyle==b.fontStyle&&
                        a.textTransform==b.textTransform&&
                        a.whiteSpace==b.whiteSpace&&
                        a.fontVariantCaps==b.fontVariantCaps&&
                        a.fontFeatureOn==b.fontFeatureOn&&a.fontFeatureOff==b.fontFeatureOff&&
                        a.lineHeightKind==b.lineHeightKind&&a.lineHeight==b.lineHeight&&
                        previous->read(a.font)==doc.read(b.font);
                }
                if(same){
                    line.layout=old.layout;
                    line.height=old.height;
                    previousLineUsed[oldIndex]=1;
                    break;
                }
            }
        }
        if(!line.layout&&SUCCEEDED(graphics.write->CreateTextLayout(text.data(),UINT32(text.size()),format,
            std::max(1.f,frame.width),1000000.f,&line.layout))){
            auto layout=line.layout.Get();
            ComPtr<IDWriteTextLayout1> spacing;
            if(std::any_of(spans.begin(),spans.end(),[](const Run& run){
                return run.item->letterSpacing!=0||run.item->wordSpacing!=0;
            }))line.layout.As(&spacing);
            bool noWrap=!spans.empty()&&std::all_of(spans.begin(),spans.end(),[](const Run& run){
                return run.item->whiteSpace==WhiteSpaceMode::NoWrap||run.item->whiteSpace==WhiteSpaceMode::Pre;
            });
            if(noWrap)layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            bool rtl=flags&Rtl;
            if(flags&AutoDirection)rtl=firstStrongRtl(text,rtl);
            layout->SetReadingDirection(rtl?DWRITE_READING_DIRECTION_RIGHT_TO_LEFT:DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
            if(flags&Center)layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            else if(flags&Justify)layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_JUSTIFIED);
            else if((flags&AlignEnd)||(rtl&&(flags&Left))||(!rtl&&(flags&Right)))layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            for(auto& run:spans){
                auto& style=*run.item;
                auto range=run.range;
                if(style.kind==Kind::Image){
                    auto object=new ImageInlineObject(run.objectWidth,run.objectHeight,run.baseline);
                    layout->SetInlineObject(object,range);
                    object->Release();
                    continue;
                }
                if(auto font=doc.read(style.font);!font.empty()&&font.size()<=80)
                    layout->SetFontFamilyName(std::wstring(font).c_str(),range);
                layout->SetFontSize(float(style.size),range);
                if(spacing&&style.letterSpacing!=0){
                    const float half=style.letterSpacing*.5f;
                    spacing->SetCharacterSpacing(half,half,0.f,range);
                }
                if(spacing&&style.wordSpacing!=0){
                    const float half=(style.wordSpacing+style.letterSpacing)*.5f;
                    const UINT32 start=range.startPosition;
                    const UINT32 textLength=UINT32(text.size());
                    if(start<textLength){
                        const UINT32 end=start+std::min(range.length,textLength-start);
                        for(UINT32 at=start;at<end;){
                            if(text[at]!=L' '){++at;continue;}
                            const UINT32 spaceStart=at++;
                            while(at<end&&text[at]==L' ')++at;
                            spacing->SetCharacterSpacing(half,half,0.f,{spaceStart,at-spaceStart});
                        }
                    }
                }
                const unsigned weight=std::clamp(std::max(style.fontWeight,(style.flags&Bold)?700u:1u),1u,999u);
                if(weight!=DWRITE_FONT_WEIGHT_NORMAL)
                    layout->SetFontWeight(static_cast<DWRITE_FONT_WEIGHT>(weight),range);
                layout->SetFontStretch(static_cast<DWRITE_FONT_STRETCH>(std::clamp(style.fontStretch,1u,9u)),range);
                if(auto variant=graphics.typography(style.fontVariantCaps,style.fontFeatureOn,style.fontFeatureOff))
                    layout->SetTypography(variant,range);
                if(style.fontStyle==FontStyle::Italic)layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC,range);
                else if(style.fontStyle==FontStyle::Oblique)layout->SetFontStyle(DWRITE_FONT_STYLE_OBLIQUE,range);
                if(style.flags&Underline)layout->SetUnderline(TRUE,range);
                if(style.strikeThrough)layout->SetStrikethrough(TRUE,range);
                unsigned color=style.color;
                if((style.flags&Placeholder)&&style.controlId<doc.items.size())
                    if(auto value=doc.formValues.find(style.domNodeId);value!=doc.formValues.end()&&!value->second.empty())
                        color=doc.items[style.controlId].color;
                if(auto b=brush(color))layout->SetDrawingEffect(b,range);
            }
            float requestedLineHeight=0.f;
            bool explicitLineHeight=false,hasNormalLineHeight=false;
            for(const auto& run:spans){
                const auto& style=*run.item;
                if(style.lineHeightKind==LineHeightKind::Normal){hasNormalLineHeight=true;continue;}
                const float requested=style.lineHeightKind==LineHeightKind::Number?
                    style.lineHeight*float(style.size):style.lineHeight;
                requestedLineHeight=std::max(requestedLineHeight,std::min(requested,8192.f));
                explicitLineHeight=true;
            }
            if(explicitLineHeight){
                UINT32 metricCount=0;
                layout->GetLineMetrics(nullptr,0,&metricCount);
                if(metricCount){
                    std::vector<DWRITE_LINE_METRICS> lineMetrics(metricCount);
                    if(SUCCEEDED(layout->GetLineMetrics(lineMetrics.data(),metricCount,&metricCount))&&!lineMetrics.empty()){
                        const float naturalHeight=lineMetrics.front().height;
                        const float targetHeight=hasNormalLineHeight?
                            std::max(naturalHeight,requestedLineHeight):requestedLineHeight;
                        if(targetHeight>0&&(!hasNormalLineHeight||targetHeight>naturalHeight)){
                            const float baseline=std::clamp(lineMetrics.front().baseline+
                                (targetHeight-naturalHeight)*.5f,0.f,targetHeight);
                            layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,targetHeight,baseline);
                        }
                    }
                }
            }
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            line.height=metrics.height;
        }
        if(line.layout){
            y+=line.height;
            extent=std::max(extent,y);
            frame.bottom=std::max(frame.bottom,y);
            if(!lines.empty()&&lines.back().y+lines.back().height>line.y)orderedLines=false;
            line.runs=std::move(spans);
            line.text=std::move(text);
            lines.push_back(std::move(line));
        }
        text.clear();spans.clear();
    };
    size_t used=0;
    auto close=[&](size_t endItem){
        if(stack.size()==1)return;
        auto frame=std::move(stack.back());stack.pop_back();
        auto& s=*frame.style;
        auto& box=boxes[frame.box];
        float content=frame.contentHeight;
        if(s.flags&TableRow){
            y=std::max(y,frame.rowBottom);
            content=std::max(content,y-frame.rowTop);
            for(auto cellIndex:frame.cells){
                auto& cell=boxes[cellIndex];
                cell.height=std::max(cell.height,frame.rowTop+content-cell.y);
            }
        }
        if(content<0)content=std::clamp(y-box.y-s.padding[0]-s.border,frame.minHeight,frame.maxHeight);
        box.height=content+frame.verticalEdges;
        extent=std::max(extent,box.y+box.height);
        y=box.y+box.height+s.margin[2];
        auto& block=blocks[frame.box];
        block.endItem=endItem;
        block.endBox=boxes.size();
        block.endLine=lines.size();
        block.characters=used-frame.firstCharacter;
        block.exitY=y;
        block.bottom=std::max(frame.bottom,box.y+box.height);
        block.reusable=block.reusable&&endItem!=0;
        auto& parent=stack.back();
        parent.bottom=std::max(parent.bottom,block.bottom);
        if(parent.style&&!block.reusable)blocks[parent.box].reusable=false;
        if((s.flags&TableCell)&&parent.style&&(parent.style->flags&TableRow))
            parent.rowBottom=std::max(parent.rowBottom,y);
    };
    DisclosureVisibility disclosure;
    std::unordered_multimap<DomNodeId,size_t> oldBlocks;
    const Layout* oldLayout=local?local:previous?previous->layout.get():nullptr;
    if(oldLayout&&oldLayout->width==width&&oldLayout->viewportHeight==viewportHeight&&
       oldLayout->scale==scale&&oldLayout->generation==generation){
        for(size_t i=0;i<oldLayout->blocks.size();++i){
            const auto& block=oldLayout->blocks[i];
            if(block.reusable)oldBlocks.emplace(oldLayout->boxes[i].style->domNodeId,i);
        }
    }
    // Bound failed comparisons on deeply nested or substantially changed pages.
    size_t comparisons=doc.items.size()*8;
    auto reuse=[&](size_t index)->size_t{
        if(oldBlocks.empty()||stack.size()<=2||!disclosure.stack.empty())return 0;
        auto& parent=stack.back();
        if(parent.columns||(parent.style&&(parent.style->flags&TableRow)))return 0;
        const auto [first,last]=oldBlocks.equal_range(doc.items[index].domNodeId);
        for(auto candidate=first;candidate!=last;++candidate){
            const size_t oldIndex=candidate->second;
            const auto& block=oldLayout->blocks[oldIndex];
            const size_t count=block.endItem-block.firstItem;
            if(count>comparisons||count>doc.items.size()-index||block.characters>charLimit-std::min<size_t>(used,charLimit)||
               block.parentX!=parent.x||block.parentWidth!=parent.width||block.parentHeight!=parent.contentHeight)
                continue;
            if(!matchesSubtree(*previous,doc,block,index,comparisons))continue;
            const float delta=y-block.entryY;
            appendSubtree(*previous,doc,*oldLayout,oldIndex,index,parent.box,delta);
            y=block.exitY+delta;
            extent=std::max(extent,block.bottom+delta);
            parent.bottom=std::max(parent.bottom,block.bottom+delta);
            used+=block.characters;
            return count;
        }
        return 0;
    };
    std::unordered_set<unsigned> replacedTextareas;
    for(size_t index=0;index<doc.items.size();++index){
        const auto& s=doc.items[index];
        if(stack.back().style&&!independentItem(s))blocks[stack.back().box].reusable=false;
        if(!disclosure.visit(s))continue;
        const bool imageElement=s.image.length||s.imageAlt.length;
        if(s.kind==Kind::Image){
            if(used>=charLimit)break;
            auto& frame=stack.back();
            float intrinsicWidth=300.f,intrinsicHeight=150.f;
            if(s.image.length)if(auto image=doc.images.find(std::wstring(doc.read(s.image)));image!=doc.images.end()&&image->second){
                intrinsicWidth=float(image->second->width);
                intrinsicHeight=float(image->second->height);
            }
            float horizontalEdges=float(2*s.border+s.padding[1]+s.padding[3]);
            float verticalEdges=float(2*s.border+s.padding[0]+s.padding[2]);
            float widthEdges=s.flags&BorderBox?horizontalEdges:0.f;
            auto bound=[&](BoxLength length,float basis,float fallback){return resolve(length,basis,width,viewportHeight,fallback);};
            float minWidth=std::max(0.f,bound(s.minWidth,frame.width,0.f)-widthEdges);
            float maxWidth=std::max(minWidth,bound(s.maxWidth,frame.width,1e9f)-widthEdges);
            float availableWidth=std::max(0.f,frame.width-s.margin[1]-s.margin[3]-horizontalEdges);
            float specifiedWidth=bound(s.width,frame.width,-1.f);
            float heightEdges=s.flags&BorderBox?verticalEdges:0.f;
            float specifiedHeight=bound(s.height,frame.contentHeight,-1.f);
            float contentWidth=specifiedWidth<0?
                (specifiedHeight<0?std::min(intrinsicWidth,availableWidth):
                 intrinsicWidth*std::max(0.f,specifiedHeight-heightEdges)/std::max(1.f,intrinsicHeight)):
                std::max(0.f,specifiedWidth-widthEdges);
            contentWidth=std::clamp(contentWidth,minWidth,maxWidth);
            float minHeight=std::max(0.f,bound(s.minHeight,frame.contentHeight,0.f)-heightEdges);
            float maxHeight=std::max(minHeight,bound(s.maxHeight,frame.contentHeight,1e9f)-heightEdges);
            float naturalHeight=intrinsicHeight*contentWidth/std::max(1.f,intrinsicWidth);
            float contentHeight=specifiedHeight<0?naturalHeight:std::max(0.f,specifiedHeight-heightEdges);
            contentHeight=std::clamp(contentHeight,minHeight,maxHeight);
            Run run{{UINT32(text.size()),1},&s};
            run.objectWidth=s.margin[3]+contentWidth+horizontalEdges+s.margin[1];
            run.objectHeight=s.margin[0]+contentHeight+verticalEdges+s.margin[2];
            run.baseline=s.margin[0]+contentHeight+verticalEdges;
            run.imageLeft=s.margin[3]+s.border+s.padding[3];
            run.imageTop=s.margin[0]+s.border+s.padding[0];
            run.imageWidth=contentWidth;
            run.imageHeight=contentHeight;
            spans.push_back(run);
            text.push_back(L'\ufffc');
            ++used;
            continue;
        }
        if(s.kind==Kind::Text||s.kind==Kind::Break){
            if(s.flags&SelectOption)continue;
            if(s.control==Control::TextArea&&s.controlId<doc.items.size()){
                auto current=doc.formValues.find(doc.items[s.controlId].domNodeId);
                if(current!=doc.formValues.end()){
                    if(!replacedTextareas.insert(s.controlId).second)continue;
                    if(current->second.empty())continue;
                    spans.push_back({{UINT32(text.size()),UINT32(current->second.size())},&s});
                    text+=current->second;
                    used+=current->second.size();
                    if(used>charLimit)break;
                    continue;
                }
            }
            // Bound expansion even if a compromised child repeats a span.
            auto rendered=s.kind==Kind::Break?std::wstring(L"\n"):displayText(doc,s);
            std::wstring_view piece=rendered;
            if(piece.empty())continue;
            used+=piece.size();
            if(used>charLimit)break;
            spans.push_back({{UINT32(text.size()),UINT32(piece.size())},&s});
            text+=piece;
            continue;
        }
        flush();
        if(s.kind==Kind::Close){close(index+1);continue;}
        if(s.kind!=Kind::Open||stack.size()>web::domDepthLimit+2)break;
        if(auto count=reuse(index)){index+=count-1;continue;}
        auto& parent=stack.back();
        blocks.push_back({parent.style?parent.box:LayoutBlock::root,index,0,0,lines.size(),0,0,
                          parent.x,parent.width,parent.contentHeight,y,0,0,
                          independentItem(s)&&disclosure.stack.empty()&&stack.size()>2&&!parent.columns&&
                          !(parent.style&&(parent.style->flags&TableRow))});
        if(stack.size()<=2&&s.backgroundKind==BackgroundKind::Solid&&s.background)paper=s.background;
        float edges=float(2*s.border+s.padding[1]+s.padding[3]);
        float outer=parent.width-s.margin[1]-s.margin[3];
        const bool borderBox=s.flags&BorderBox;
        auto bound=[&](BoxLength length,float basis,float fallback){
            return resolve(length,basis,width,viewportHeight,fallback);
        };
        float widthEdges=borderBox?edges:0.f;
        float minWidth=std::max(0.f,bound(s.minWidth,parent.width,0.f)-widthEdges);
        float maxWidth=std::max(minWidth,bound(s.maxWidth,parent.width,1e9f)-widthEdges);
        float intrinsicWidth=300.f,intrinsicHeight=150.f;
        if(s.image.length)if(auto image=doc.images.find(std::wstring(doc.read(s.image)));image!=doc.images.end()&&image->second){
            intrinsicWidth=float(image->second->width);
            intrinsicHeight=float(image->second->height);
        }
        float imageWidth=imageElement?std::min(intrinsicWidth,std::max(0.f,outer-edges)):-1.f;
        float contentWidth=bound(s.width,parent.width,imageWidth);
        if(contentWidth<0)contentWidth=std::max(0.f,outer-edges);
        else contentWidth=std::max(0.f,contentWidth-widthEdges);
        float boxWidth=std::clamp(contentWidth,minWidth,maxWidth)+edges;
        float verticalEdges=float(2*s.border+s.padding[0]+s.padding[2]);
        float heightEdges=borderBox?verticalEdges:0.f;
        float minHeight=std::max(0.f,bound(s.minHeight,parent.contentHeight,0.f)-heightEdges);
        float maxHeight=std::max(minHeight,bound(s.maxHeight,parent.contentHeight,1e9f)-heightEdges);
        float imageHeight=imageElement?intrinsicHeight*contentWidth/std::max(1.f,intrinsicWidth):-1.f;
        float contentHeight=bound(s.height,parent.contentHeight,imageHeight);
        if(contentHeight>=0)contentHeight=std::clamp(contentHeight-heightEdges,minHeight,maxHeight);
        float x=parent.x+s.margin[3];
        float remaining=outer-boxWidth;
        if(remaining>=0.f&&(s.flags&(AutoLeft|AutoRight))){
            if(s.flags&AutoLeft)x+=remaining*((s.flags&AutoRight)?.5f:1.f);
        }else if(s.flags&Rtl){
            x+=remaining;
        }
        if((s.flags&TableCell)&&parent.columns&&parent.style&&(parent.style->flags&TableRow)){
            const float track=parent.width/parent.columns;
            const auto first=parent.nextColumn;
            parent.nextColumn+=s.columnSpan;
            boxWidth=track*s.columnSpan;
            x=parent.x+track*first;
            if(parent.tableRtl)x=parent.x+parent.width-track*parent.nextColumn;
            y=parent.rowTop;
            parent.cells.push_back(boxes.size());
        }
        y+=s.margin[0];
        boxes.push_back({x,y,boxWidth,0,&s,s.summaryElement&&parent.style&&parent.style->detailsOpen});
        if((s.flags&Table)&&columnsByItem.empty())columnsByItem=tableColumns(doc);
        const unsigned tracks=s.flags&Table?columnsByItem[index]:parent.columns;
        const bool rtl=s.flags&Table?bool(s.flags&Rtl):parent.tableRtl;
        y+=s.border+s.padding[0];
        const float markerSpace=s.summaryElement?s.size+4.f:0.f;
        if(s.summaryElement)minHeight=std::min(maxHeight,std::max(minHeight,s.size*1.25f));
        stack.push_back({x+s.border+s.padding[3]+((s.flags&Rtl)?0.f:markerSpace),
                         std::max(0.f,boxWidth-edges-markerSpace),boxes.size()-1,&s,
                         contentHeight,minHeight,maxHeight,verticalEdges,tracks,0,rtl,y,y});
        stack.back().firstCharacter=used;
    }
    flush();
    while(stack.size()>1)close(0);
    height=std::max(y,extent)+(doc.meta.limited?42.f:0.f);
    indexOverflowClips();
}

} // namespace web
