#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace web {
using DomNodeId=std::uint32_t;
constexpr unsigned htmlLimit=1024*1024, textLimit=64*1024, iconLimit=256*1024, imageLimit=4*1024*1024;
constexpr unsigned sheetLimit=16, sheetBytes=128*1024, domDepthLimit=160, domNodeLimit=50000;
constexpr unsigned stylesheetBudget=sheetLimit*sheetBytes;
constexpr unsigned resourceBuffer=htmlLimit>stylesheetBudget?htmlLimit:stylesheetBudget;
using Sheets=std::array<std::string,sheetLimit>;
constexpr unsigned itemLimit=8192, charLimit=512*1024, iconSide=32;
constexpr unsigned gradientStopLimit=8;
struct Span { unsigned start=0,length=0; };
enum class DomNodeKind : std::uint8_t { Element,Text,Document,Other };
struct DomNodeRecord { DomNodeId id=0,parent=0;std::uint64_t fingerprint=0;DomNodeKind kind=DomNodeKind::Other;DomNodeId previousSibling=0; };
enum class DomMutationKind : unsigned { Inserted,Removed,Reparented,Reordered,Updated };
struct DomMutation {
    DomMutationKind kind=DomMutationKind::Inserted;
    DomNodeId node=0,oldParent=0,newParent=0,oldPreviousSibling=0,newPreviousSibling=0;
};
enum class Kind : unsigned { Open,Close,Text,Break,Image };
enum class Control : unsigned { None,Text,Checkbox,Radio,TextArea,Select,Button,Hidden,Range };
enum class TextType : unsigned { Plain,Email,Url,Number };
enum class ObjectFit : unsigned { Fill,Contain,Cover };
enum class BackgroundSize : unsigned { Auto,Contain,Cover,Explicit };
enum class BackgroundKind : unsigned { Solid,LinearGradient,RadialGradient };
enum class BackgroundRepeat : unsigned { Both,Horizontal,Vertical,None };
enum class GradientDirection : unsigned { Angle,TopRight,BottomRight,BottomLeft,TopLeft };
enum Flags : unsigned {
    Bold=1,Italic=2,Underline=4,Rtl=8,Center=16,Right=32,Left=64,Pre=128,BorderBox=256,
    AutoLeft=512,AutoRight=1024,AlignEnd=2048,AutoDirection=4096,Table=8192,TableRow=16384,TableCell=32768,
    Checked=65536,Placeholder=131072,Password=262144,SelectOption=524288,Submit=1048576,HasValue=2097152,
    Disabled=4194304,Required=8388608,ReadOnly=16777216,InitialChecked=33554432,Reset=67108864,
    NoValidate=134217728,Multiple=268435456,LinkNewContext=536870912,FormNewContext=1073741824
};
// No pointers, handles or native font objects cross IPC. DOM IDs are opaque and per-document.
enum class SizeUnit : unsigned { Auto, Pixels, Percent, ViewWidth, ViewHeight };
struct BoxLength { float value=0; SizeUnit unit=SizeUnit::Auto; };
enum class ListStyle : unsigned { Disc, Circle, Square, Decimal, LowerAlpha, UpperAlpha, LowerRoman, UpperRoman, None };
struct Item {
    Kind kind=Kind::Text;
    DomNodeId domNodeId=0;
    DomNodeId parentDomNodeId=0;
    unsigned flags=0,color=0xff202124,background=0,borderColor=0xff202124;
    ObjectFit objectFit=ObjectFit::Fill;
    float objectPositionX=.5f,objectPositionY=.5f;
    float objectOffsetX=0.f,objectOffsetY=0.f;
    bool objectFromRight=false,objectFromBottom=false;
    BackgroundKind backgroundKind=BackgroundKind::Solid;
    std::array<unsigned,gradientStopLimit> gradientColors{0xff000000,0xffffffff};
    std::array<float,gradientStopLimit> gradientPositions{0.f,1.f};
    unsigned gradientStopCount=2;
    float gradientAngle=180.f;
    GradientDirection gradientDirection=GradientDirection::Angle;
    bool gradientRepeating=false;
    float radialCenterX=.5f,radialCenterY=.5f;
    float radialOffsetX=0.f,radialOffsetY=0.f,radialRadiusX=0.f,radialRadiusY=0.f;
    bool radialFromRight=false,radialFromBottom=false,radialExplicitRadius=false,radialEllipse=false;
    Span backgroundImage{};
    BackgroundRepeat backgroundRepeat=BackgroundRepeat::Both;
    BackgroundSize backgroundSize=BackgroundSize::Auto;
    BoxLength backgroundWidth{},backgroundHeight{};
    float backgroundPositionX=0.f,backgroundPositionY=0.f;
    float backgroundOffsetX=0.f,backgroundOffsetY=0.f;
    bool backgroundFromRight=false,backgroundFromBottom=false;
    int size=16,border=0;
    BoxLength width,height,minWidth,maxWidth,minHeight,maxHeight;
    int margin[4]{},padding[4]{};
    Span font{},link{},text{},marker{},name{},placeholder{},optionValue{},value{},formAction{},elementId{},labelFor{},minValue{},maxValue{},stepValue{},image{},imageAlt{};
    ListStyle listStyle=ListStyle::Disc;
    unsigned columnSpan=1,linkId=0,implicitLabel=0;
    Control control=Control::None;
    TextType textType=TextType::Plain;
    unsigned controlId=0,formId=0,minLength=0,maxLength=4096;
    bool formPost=false,formValid=true,lazyImage=false;
};
struct Meta {
    unsigned html=0,complete=0,limited=0,count=0,used=0,domCount=0;
    Span title{},icon{},encoding{};
    unsigned pendingStyles=0;
    Span sheets[sheetLimit]{};
};
struct Packet {
    Meta meta;
    DomNodeRecord domNodes[domNodeLimit];
    Item items[itemLimit];
    wchar_t text[charLimit];
};
struct Layout;
struct ImageData {unsigned width=0,height=0;std::vector<std::uint32_t> pixels;};
struct TextPoint { unsigned item=0,offset=0; };
struct Document {
    Meta meta;
    std::wstring text,title,icon;
    std::vector<DomNodeRecord> domNodes;
    std::vector<DomMutation> domMutations;
    std::vector<Item> items;
    std::unordered_map<DomNodeId,DomNodeId> domParents;
    std::unordered_map<DomNodeId,DomNodeId> domPreviousSiblings;
    std::unordered_map<DomNodeId,std::uint64_t> domFingerprints;
    std::unordered_map<DomNodeId,DomNodeKind> domKinds;
    std::unordered_map<DomNodeId,unsigned> linkItemsByNode;
    std::unordered_map<DomNodeId,std::wstring> formValues;
    // Both the select key and selected option value use stable DOM node IDs.
    std::unordered_map<DomNodeId,DomNodeId> formSelections;
    std::unordered_map<std::wstring,std::shared_ptr<const ImageData>> images;
    unsigned focusedControl=~0u;
    unsigned focusedLink=0;
    TextPoint selectionAnchor{},selectionFocus{};
    bool hasSelection=false;
    std::wstring findQuery;
    bool findActive=false;
    std::shared_ptr<Layout> layout;
    std::shared_ptr<const Document> previousLayout;
    std::vector<DomNodeId> domEventPath(DomNodeId target) const {
        std::vector<DomNodeId> path;
        if(auto kind=domKinds.find(target);kind!=domKinds.end()&&kind->second==DomNodeKind::Text){
            auto parent=domParents.find(target);
            if(parent==domParents.end()||!parent->second)return path;
            target=parent->second;
        }
        for(unsigned depth=0;target&&depth<=domDepthLimit;++depth){
            path.push_back(target);
            auto parent=domParents.find(target);
            if(parent==domParents.end()||!parent->second)break;
            target=parent->second;
            for(auto ancestor:path)if(ancestor==target)return path;
        }
        return path;
    }
    std::wstring_view read(Span span) const {
        if(span.start>text.size()||span.length>text.size()-span.start)return {};
        return std::wstring_view(text).substr(span.start,span.length);
    }
};
struct RangeState {double minimum=0,maximum=100,step=1,value=50;bool anyStep=false;};
RangeState rangeState(const Document&,const Item&);
bool setRangeValue(Document&,const Item&,double);
class Parser {
    struct State;
    std::unique_ptr<State> state;
public:
    Parser(std::wstring_view url,std::wstring_view mime,float density=1.f,float viewportWidth=1280.f);
    ~Parser();
    bool feed(std::string_view chunk,bool last);
    void apply(const Sheets&);
    void setViewport(float density,float viewportWidth);
    void snapshot(Packet& output);
};
bool decodeIcon(const char*,unsigned,std::uint32_t*);
bool decodeImage(const char*,unsigned,ImageData&);
bool decodeSvgImage(const char*,unsigned,ImageData&);
bool supportsImageMime(std::wstring_view);
}
