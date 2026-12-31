#include "web_font.h"
#include <algorithm>
#include <climits>
#include <cwctype>
#include <optional>
#include <tuple>
#include <unordered_set>

namespace web {
namespace {
using Microsoft::WRL::ComPtr;

ComPtr<IDWriteFactory5> factory(){
    ComPtr<IDWriteFactory5> result;
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory5),
        reinterpret_cast<IUnknown**>(result.GetAddressOf()));
    return result;
}

std::uint32_t bigEndian(std::string_view bytes,size_t offset){
    std::uint32_t result=0;
    for(size_t i=0;i<4;++i)result=(result<<8)|static_cast<unsigned char>(bytes[offset+i]);
    return result;
}

bool equalName(std::wstring_view a,std::wstring_view b){
    return a.size()==b.size()&&CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),TRUE)==CSTR_EQUAL;
}

struct Family {
    std::wstring name;
    bool generic=false;
};

std::vector<Family> families(const Document& doc,const Item& item){
    auto value=doc.read(item.fontList);
    if(value.empty())value=doc.read(item.font);
    std::vector<Family> result;
    while(!value.empty()&&result.size()<12){
        size_t end=0;
        wchar_t quote=0;
        for(;end<value.size();++end){
            wchar_t c=value[end];
            if(quote){
                if(c==L'\\'&&end+1<value.size())++end;
                else if(c==quote)quote=0;
            }else if(c==L'"'||c==L'\'')quote=c;
            else if(c==L',')break;
        }
        auto name=value.substr(0,end);
        const auto begin=name.find_first_not_of(L" \t\r\n");
        if(begin!=name.npos){
            name=name.substr(begin,name.find_last_not_of(L" \t\r\n")-begin+1);
            bool quoted=name.size()>1&&(name.front()==L'"'||name.front()==L'\'')&&name.back()==name.front();
            if(quoted){name.remove_prefix(1);name.remove_suffix(1);}
            bool generic=false;
            if(!quoted){
                if(equalName(name,L"sans-serif")||equalName(name,L"system-ui")){name=L"Segoe UI";generic=true;}
                else if(equalName(name,L"serif")){name=L"Times New Roman";generic=true;}
                else if(equalName(name,L"monospace")){name=L"Consolas";generic=true;}
                else if(equalName(name,L"cursive")){name=L"Comic Sans MS";generic=true;}
                else if(equalName(name,L"fantasy")){name=L"Impact";generic=true;}
            }
            if(!name.empty()&&name.size()<=128)result.push_back({std::wstring(name),generic});
        }
        if(end==value.size())break;
        value.remove_prefix(end+1);
    }
    return result;
}

IDWriteFontCollection* systemFonts(){
    static const auto collection=[]{
        ComPtr<IDWriteFactory> writer;
        ComPtr<IDWriteFontCollection> fonts;
        if(SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(writer.GetAddressOf()))))writer->GetSystemFontCollection(&fonts,FALSE);
        return fonts;
    }();
    return collection.Get();
}
bool systemHas(const Family& family){
    if(family.generic)return true;
    auto fonts=systemFonts();
    UINT32 index=0;
    BOOL exists=FALSE;
    return fonts&&SUCCEEDED(fonts->FindFamilyName(family.name.c_str(),&index,&exists))&&exists;
}

bool applies(const FontFaceRule& face,std::uint32_t code){
    if(!face.rangeCount)return true;
    for(unsigned i=0;i<face.rangeCount;++i)
        if(code>=face.ranges[i].first&&code<=face.ranges[i].last)return true;
    return false;
}

unsigned weightDistance(unsigned wanted,unsigned minimum,unsigned maximum){
    if(wanted>=minimum&&wanted<=maximum)return 0;
    if(wanted>=400&&wanted<=500){
        if(minimum>wanted&&minimum<=500)return minimum-wanted;
        if(maximum<wanted)return 1000+wanted-maximum;
        return 2000+minimum-wanted;
    }
    const bool heavier=wanted>500;
    if(maximum<wanted)return (heavier?0:1000)+wanted-maximum;
    return (heavier?1000:0)+minimum-wanted;
}
auto score(const Item& item,const FontFaceRule& face,size_t index){
    unsigned stretch=0;
    if(item.fontStretch<face.minStretch)
        stretch=(item.fontStretch<=5?10:0)+face.minStretch-item.fontStretch;
    else if(item.fontStretch>face.maxStretch)
        stretch=(item.fontStretch>5?10:0)+item.fontStretch-face.maxStretch;
    const unsigned style=item.fontStyle==face.style?0:
        item.fontStyle!=FontStyle::Normal&&face.style!=FontStyle::Normal?1:2;
    const auto wanted=std::clamp(std::max(item.fontWeight,(item.flags&Bold)?700u:1u),1u,999u);
    return std::tuple(stretch,style,weightDistance(wanted,face.minWeight,face.maxWeight),fontFaceLimit-index);
}

struct Choice {
    size_t index;
    const FontFaceRule* rule;
    const WebFont* asset;
    bool failed;
};
struct Group {
    Family family;
    std::vector<Choice> choices;
    bool system=false;
};

std::vector<Group> choices(const Document& doc,const Item& item,const std::vector<std::wstring>& keys){
    std::vector<Group> groups;
    for(auto family:families(doc,item)){
        Group group{std::move(family),{},false};
        if(!group.family.generic)for(size_t i=0;i<doc.fontFaces.size();++i){
            const auto& face=doc.fontFaces[i];
            if(!equalName(doc.read(face.family),group.family.name))continue;
            auto found=doc.webFonts.find(keys[i]);
            group.choices.push_back({i,&face,found!=doc.webFonts.end()?found->second.get():nullptr,
                found!=doc.webFonts.end()&&!found->second});
            if(auto elapsed=doc.fontLoadTimes.find(keys[i]);elapsed!=doc.fontLoadTimes.end()){
                const bool late=(face.display==FontDisplay::Optional&&elapsed->second>100)||
                    (face.display==FontDisplay::Fallback&&elapsed->second>3000);
                if(late){group.choices.back().asset=nullptr;group.choices.back().failed=true;}
            }
        }
        group.system=group.choices.empty()&&systemHas(group.family);
        std::stable_sort(group.choices.begin(),group.choices.end(),[&](const Choice& a,const Choice& b){
            return score(item,*a.rule,a.index)<score(item,*b.rule,b.index);
        });
        groups.push_back(std::move(group));
        if(groups.back().system)break;
    }
    return groups;
}

std::uint32_t scalar(std::wstring_view text,size_t& offset){
    std::uint32_t code=text[offset++];
    if(code>=0xd800&&code<=0xdbff&&offset<text.size()){
        std::uint32_t low=text[offset];
        if(low>=0xdc00&&low<=0xdfff){++offset;return 0x10000+((code-0xd800)<<10)+(low-0xdc00);}
    }
    return code;
}

const Choice* pick(const std::vector<Group>& groups,std::uint32_t code){
    for(const auto& group:groups){
        for(const auto& candidate:group.choices){
            if(candidate.failed||!applies(*candidate.rule,code))continue;
            if(candidate.asset&&!candidate.asset->contains(code))break;
            return &candidate;
        }
        if(group.system)return nullptr;
    }
    return nullptr;
}

std::vector<std::wstring> keysFor(const Document& doc){
    std::vector<std::wstring> keys;
    keys.reserve(doc.fontFaces.size());
    for(const auto& rule:doc.fontFaces)keys.push_back(webFontKey(doc,rule));
    return keys;
}
}

WebFont::~WebFont(){
    face.Reset();
    collection.Reset();
    if(registered)factory->UnregisterFontFileLoader(loader.Get());
}

bool WebFont::contains(std::uint32_t codePoint) const{
    if(!coverage.empty()){
        auto found=std::lower_bound(coverage.begin(),coverage.end(),codePoint,
            [](const DWRITE_UNICODE_RANGE& range,std::uint32_t code){return range.last<code;});
        return found!=coverage.end()&&found->first<=codePoint;
    }
    UINT16 glyph=0;
    return SUCCEEDED(face->GetGlyphIndices(&codePoint,1,&glyph))&&glyph!=0;
}

std::shared_ptr<const WebFont> unpackWebFont(std::string_view data,FontContainer expected){
    if(data.size()<12||data.size()>fontTransferLimit)return {};
    const auto magic=data.substr(0,4);
    const bool woff=magic=="wOFF",woff2=magic=="wOF2";
    const bool raw=magic=="OTTO"||magic==std::string_view("\0\1\0\0",4);
    if((!woff&&!woff2&&!raw)||(expected==FontContainer::Woff&&!woff)||
       (expected==FontContainer::Woff2&&!woff2)||(expected==FontContainer::OpenType&&!raw))return {};
    if((woff||woff2)&&(data.size()<(woff?44:48)||bigEndian(data,8)!=data.size()||
        bigEndian(data,16)<12||bigEndian(data,16)>fontDecodedLimit))return {};
    auto font=std::make_shared<WebFont>();
    font->factory=factory();
    if(!font->factory)return {};
    ComPtr<IDWriteFontFileStream> decoded;
    const void* fragment=nullptr;
    void* context=nullptr;
    UINT64 size=data.size();
    const void* bytes=data.data();
    if(woff||woff2){
        auto container=woff?DWRITE_CONTAINER_TYPE_WOFF:DWRITE_CONTAINER_TYPE_WOFF2;
        if(FAILED(font->factory->UnpackFontFile(container,bytes,UINT32(size),&decoded))||
           FAILED(decoded->GetFileSize(&size))||size<12||size>fontDecodedLimit||
           FAILED(decoded->ReadFileFragment(&fragment,0,size,&context)))return {};
        bytes=fragment;
    }
    ComPtr<IDWriteFontFile> file;
    HRESULT result=font->factory->CreateInMemoryFontFileLoader(&font->loader);
    if(SUCCEEDED(result)){
        result=font->factory->RegisterFontFileLoader(font->loader.Get());
        if(SUCCEEDED(result)){
            font->registered=true;
            result=font->loader->CreateInMemoryFontFileReference(font->factory.Get(),bytes,UINT32(size),nullptr,&file);
        }
    }
    if(decoded&&fragment)decoded->ReleaseFileFragment(context);
    if(FAILED(result))return {};
    ComPtr<IDWriteFontSetBuilder1> builder;
    ComPtr<IDWriteFontSet> set;
    if(FAILED(font->factory->CreateFontSetBuilder(&builder))||FAILED(builder->AddFontFile(file.Get()))||
       FAILED(builder->CreateFontSet(&set))||set->GetFontCount()!=1||
       FAILED(font->factory->CreateFontCollectionFromFontSet(set.Get(),&font->collection))||
       !font->collection->GetFontFamilyCount())return {};
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteLocalizedStrings> names;
    ComPtr<IDWriteFont> first;
    if(FAILED(static_cast<IDWriteFontCollection*>(font->collection.Get())->GetFontFamily(0,&family))||
       FAILED(family->GetFamilyNames(&names))||!names->GetCount()||
       FAILED(family->GetFont(0,&first))||FAILED(first->CreateFontFace(&font->face)))return {};
    UINT32 length=0;
    if(FAILED(names->GetStringLength(0,&length))||!length||length>256)return {};
    font->family.resize(length+1);
    if(FAILED(names->GetString(0,font->family.data(),length+1)))return {};
    font->family.resize(length);
    ComPtr<IDWriteFontFace1> face1;
    if(SUCCEEDED(font->face.As(&face1))){
        UINT32 count=0;
        face1->GetUnicodeRanges(0,nullptr,&count);
        if(count&&count<=4096){
            font->coverage.resize(count);
            if(FAILED(face1->GetUnicodeRanges(count,font->coverage.data(),&count)))font->coverage.clear();
            else std::sort(font->coverage.begin(),font->coverage.end(),[](auto a,auto b){return a.first<b.first;});
        }
    }
    font->bytes=size_t(size);
    return font;
}

std::wstring webFontKey(const Document& doc,const FontFaceRule& rule){
    std::wstring key;
    for(unsigned i=0;i<rule.sourceCount;++i){
        key+=wchar_t(L'0'+unsigned(rule.sources[i].format));
        key.append(doc.read(rule.sources[i].url));
        key+=L'\n';
    }
    return key;
}

bool sameWebFontRules(const Document& previous,const Document& current){
    if(previous.fontFaces.size()!=current.fontFaces.size())return false;
    for(size_t i=0;i<current.fontFaces.size();++i){
        auto a=previous.fontFaces[i];
        const auto& b=current.fontFaces[i];
        if(previous.read(a.family)!=current.read(b.family)||a.sourceCount!=b.sourceCount||
           webFontKey(previous,a)!=webFontKey(current,b))return false;
        a.family=b.family;
        a.sources=b.sources;
        if(a!=b)return false;
    }
    return true;
}

std::vector<size_t> requiredWebFonts(const Document& doc){
    std::vector<size_t> result;
    if(doc.fontFaces.empty()||!factory())return result;
    const auto keys=keysFor(doc);
    std::unordered_set<size_t> queued;
    for(const auto& item:doc.items){
        if(item.kind!=Kind::Text||(!item.font.length&&!item.fontList.length))continue;
        const auto text=doc.read(item.text);
        if(text.empty())continue;
        auto groups=choices(doc,item,keys);
        if(std::none_of(groups.begin(),groups.end(),[](const Group& group){return !group.choices.empty();}))continue;
        for(size_t offset=0;offset<text.size();){
            const auto code=scalar(text,offset);
            if(code<=32)continue;
            if(auto choice=pick(groups,code);choice&&!choice->asset&&queued.insert(choice->index).second)
                result.push_back(choice->index);
        }
    }
    return result;
}

void applyDocumentFont(IDWriteTextLayout& layout,const Document& doc,const Item& item,
                       std::wstring_view text,DWRITE_TEXT_RANGE range){
    if(!item.font.length&&!item.fontList.length)return;
    if(doc.fontFaces.empty()){
        for(const auto& family:families(doc,item))if(systemHas(family)){
            layout.SetFontFamilyName(family.name.c_str(),range);
            return;
        }
        if(auto font=doc.read(item.font);!font.empty()&&font.size()<=128)
            layout.SetFontFamilyName(std::wstring(font).c_str(),range);
        return;
    }
    auto keys=keysFor(doc);
    auto groups=choices(doc,item,keys);
    for(const auto& group:groups)if(group.system){
        layout.SetFontFamilyName(group.family.name.c_str(),range);
        break;
    }
    const auto length=std::min<size_t>(text.size(),range.length);
    const WebFont* active=nullptr;
    size_t start=0,offset=0;
    auto set=[&](size_t end){
        if(!active||start>=end)return;
        DWRITE_TEXT_RANGE slice{range.startPosition+UINT32(start),UINT32(end-start)};
        if(SUCCEEDED(layout.SetFontCollection(active->collection.Get(),slice)))
            layout.SetFontFamilyName(active->family.c_str(),slice);
    };
    while(offset<length){
        const size_t from=offset;
        const auto code=scalar(text.substr(0,length),offset);
        auto choice=pick(groups,code);
        const auto* selected=choice?choice->asset:nullptr;
        // Keep joiners, nonbreaking spaces and combining marks with their base face.
        WORD type=0;
        if(active&&(code==0x20||code==0xa0||code==0x200c||code==0x200d||
           (code<=0xffff&&GetStringTypeW(CT_CTYPE3,text.data()+from,1,&type)&&(type&C3_NONSPACING))))
            selected=active;
        if(selected!=active){set(from);active=selected;start=from;}
    }
    set(length);
}
} // namespace web
