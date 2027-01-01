#pragma once
#include <array>
#include <algorithm>
#include "budget.h"
#include "form_data.h"
#include "dom_events.h"
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace web {

constexpr unsigned htmlLimit=4u<<20, textLimit=64*1024, iconLimit=256*1024, imageLimit=8u<<20;
constexpr unsigned sheetLimit=16, sheetBytes=6u<<20, domDepthLimit=160, domNodeLimit=50000;
constexpr unsigned stylesheetBudget=budget::sheets*budget::MiB;
constexpr unsigned resourceBuffer=htmlLimit>stylesheetBudget?htmlLimit:stylesheetBudget;
struct SheetPayload {std::string bytes;std::wstring finalUrl;};
using Sheets=std::array<SheetPayload,sheetLimit>;
constexpr unsigned itemLimit=20480, charLimit=1024*1024, iconSide=32;
constexpr unsigned gradientStopLimit=8,markerTextLimit=128;
struct Span { unsigned start=0,length=0;bool operator==(const Span&) const=default; };
enum class DomNodeKind : std::uint8_t { Element,Text,Document,Other };
struct DomNodeRecord {
    DomNodeId id=0,parent=0;
    std::uint64_t fingerprint=0;
    DomNodeKind kind=DomNodeKind::Other;
    DomNodeId previousSibling=0,firstChild=0,nextSibling=0;
    bool operator==(const DomNodeRecord&) const=default;
};
enum class DomMutationKind : unsigned { Inserted,Removed,Reparented,Reordered,TextChanged,AttributesChanged,Updated };
struct DomMutation {
    DomMutationKind kind=DomMutationKind::Inserted;
    DomNodeId node=0,oldParent=0,newParent=0,oldPreviousSibling=0,newPreviousSibling=0;
    unsigned subtreeSize=0;
};
enum class Kind : unsigned { Open,Close,Text,Break,Image,TableColumn };
enum class Control : unsigned { None,Text,Checkbox,Radio,TextArea,Select,Button,Hidden,Range,Color };
enum class TextType : unsigned { Plain,Email,Url,Number,Search,Date,Month,Week,Time,LocalDateTime };
enum class ObjectFit : unsigned { Fill,Contain,Cover,None,ScaleDown };
enum class BackgroundAttachment : unsigned char { Scroll, Fixed, Local };
enum class BackgroundBox : unsigned char { Border, Padding, Content };
enum class BackgroundSize : unsigned { Auto,Contain,Cover,Explicit };
enum class BackgroundKind : unsigned { Solid,LinearGradient,RadialGradient };
enum class BackgroundRepeat : unsigned {
    Both=0, Horizontal=1, Vertical=2, None=3, RoundX=4, RoundY=8, SpaceX=16, SpaceY=32
};
enum class GradientDirection : unsigned { Angle,TopRight,BottomRight,BottomLeft,TopLeft };
enum class LineHeightKind : unsigned { Normal,Length,Number };
enum class FontStyle : unsigned { Normal,Italic,Oblique };
enum class TextTransform : unsigned { None,Capitalize,Uppercase,Lowercase };
enum class WordBreak : unsigned char { Normal, BreakAll, BreakWord };
enum class OverflowWrap : unsigned char { Normal, Anywhere, BreakWord };
enum class OverscrollBehavior : unsigned char { Auto, Contain, None };
enum class ScrollbarWidth : unsigned char { Auto, Thin, None };
enum class DecorationStyle : unsigned char { Solid, Double, Dotted, Dashed, Wavy };
enum class AccentMode : unsigned char { Auto, Color, CurrentColor };
enum class UserSelect : unsigned char { Auto, None, Text, All };
enum class CursorStyle : unsigned char {
    Auto, Default, None, Pointer, Text, Crosshair, Help, Wait, Progress,
    Move, NoDrop, ResizeHorizontal, ResizeVertical, ResizeNorthEast, ResizeNorthWest
};
enum class OverflowMode : unsigned char { Visible, Clip, Hidden, Auto, Scroll };
enum class WhiteSpaceMode : unsigned { Normal,NoWrap,Pre,PreWrap,PreLine,BreakSpaces };
enum class FontVariantCaps : unsigned { Normal,SmallCaps,AllSmallCaps,PetiteCaps,AllPetiteCaps,Unicase,TitlingCaps };
enum class FontVariantFeature : unsigned {
    StandardLigatures,ContextualLigatures,DiscretionaryLigatures,HistoricalLigatures,ContextualAlternates,
    LiningNumbers,OldstyleNumbers,ProportionalNumbers,TabularNumbers,DiagonalFractions,StackedFractions,
    Ordinal,SlashedZero,Jis78,Jis83,Jis90,Jis04,Simplified,Traditional,FullWidth,ProportionalWidth,Ruby,
    Subscript,Superscript,HistoricalForms
};
constexpr std::uint64_t fontVariantFeatureBit(FontVariantFeature feature){return std::uint64_t(1)<<unsigned(feature);}
enum Flags : unsigned {
    Bold=1,Italic=2,Underline=4,Rtl=8,Center=16,Right=32,Left=64,Inert=128,BorderBox=256,
    AutoLeft=512,AutoRight=1024,AlignEnd=2048,AutoDirection=4096,Table=8192,TableRow=16384,TableCell=32768,
    Checked=65536,Placeholder=131072,Password=262144,SelectOption=524288,Submit=1048576,HasValue=2097152,
    Disabled=4194304,Required=8388608,ReadOnly=16777216,InitialChecked=33554432,Reset=67108864,
    NoValidate=134217728,Multiple=268435456,LinkNewContext=536870912,FormNewContext=1073741824,
    Justify=2147483648u
};
// No pointers, handles or native font objects cross IPC. DOM IDs are opaque and per-document.
enum class InlineAlign : unsigned { Baseline, Middle, Sub, Super, Offset, Top, Bottom };
enum class SizeUnit : unsigned { Auto, Pixels, Percent, ViewWidth, ViewHeight, Calculated };
enum class IntrinsicSize : unsigned char { None, Minimum, Maximum, Fit };
struct BoxLength {
    float value=0;
    SizeUnit unit=SizeUnit::Auto;
    float percent=0,vw=0,vh=0;
    IntrinsicSize intrinsic=IntrinsicSize::None;
    constexpr BoxLength()=default;
    constexpr BoxLength(int px):value(float(px)),unit(SizeUnit::Pixels){}
    constexpr BoxLength(float amount,SizeUnit type):value(amount),unit(type){}
    bool operator==(const BoxLength&) const=default;
};
inline float resolveBoxLength(BoxLength length,float basis,float viewportWidth,float viewportHeight,float fallback,float minimum=0.f){
    float value=length.value;
    switch(length.unit){
    case SizeUnit::Auto:return fallback;
    case SizeUnit::Pixels:break;
    case SizeUnit::Percent:if(basis<0)return fallback;value*=basis/100;break;
    case SizeUnit::ViewWidth:value*=viewportWidth/100;break;
    case SizeUnit::ViewHeight:value*=viewportHeight/100;break;
    case SizeUnit::Calculated:
        if(basis<0&&length.percent!=0)return fallback;
        value+=(length.percent*std::max(0.f,basis)+length.vw*viewportWidth+length.vh*viewportHeight)*.01f;
        break;
    }
    return std::clamp(value,minimum,8192.f);
}

inline void resolveFrameDefaults(BoxLength& width,BoxLength& height,float ratio){
    // An iframe has default dimensions but no intrinsic aspect ratio.
    const bool autoWidth=width.unit==SizeUnit::Auto&&width.intrinsic==IntrinsicSize::None;
    const bool autoHeight=height.unit==SizeUnit::Auto&&height.intrinsic==IntrinsicSize::None;
    if(autoWidth&&(autoHeight||ratio<=0))width=BoxLength(300);
    if(autoHeight&&ratio<=0)height=BoxLength(150);
}

enum class PositionMode : unsigned char { Static, Relative, Absolute, Fixed, Sticky };
struct PositionStyle {
    PositionMode mode=PositionMode::Static;
    std::array<BoxLength,4> inset{};
    int z=0;
    bool zAuto=true,inlineBox=false;
    bool outOfFlow() const {return mode==PositionMode::Absolute||mode==PositionMode::Fixed;}
    bool operator==(const PositionStyle&) const=default;
};
enum class FlexDirection : unsigned char { Row, RowReverse, Column, ColumnReverse };
enum class FlexWrap : unsigned char { NoWrap, Wrap, WrapReverse };
enum class FlexAlign : unsigned char { Auto, Start, End, Center, Stretch, Between, Around, Evenly, Baseline };
struct FlexStyle {
    bool container=false,inlineContainer=false,basisContent=false;
    FlexDirection direction=FlexDirection::Row;
    FlexWrap wrap=FlexWrap::NoWrap;
    FlexAlign justify=FlexAlign::Auto,items=FlexAlign::Stretch;
    FlexAlign content=FlexAlign::Stretch,self=FlexAlign::Auto;
    int order=0;
    float grow=0,shrink=1;
    BoxLength basis,rowGap,colGap;
    bool operator==(const FlexStyle&) const=default;
};
struct GridStyle {
    bool container=false,inlineContainer=false,columnFlow=false,dense=false;
    FlexAlign justifyItems=FlexAlign::Stretch,justifySelf=FlexAlign::Auto;
    Span columns,rows,autoColumns,autoRows,areas,area;
    Span columnStart,columnEnd,rowStart,rowEnd;
    bool operator==(const GridStyle&) const=default;
};
enum class ListStyle : unsigned { Disc, Circle, Square, Decimal, LowerAlpha, UpperAlpha, LowerRoman, UpperRoman, None };
struct Outline {
    enum class Style : unsigned { None, Solid, Dotted, Dashed, Double };
    Style style=Style::None;
    float width=3,offset=0;
    unsigned color=0;
    bool currentColor=true;
    bool operator==(const Outline&) const=default;
};

struct BoxShadow {
    float x=0,y=0,blur=0,spread=0;
    unsigned color=0;
    bool currentColor=true,inset=false;
    bool operator==(const BoxShadow&) const=default;
};
constexpr unsigned boxShadowLimit=4;

struct Item {
    std::array<BoxShadow,boxShadowLimit> shadows{};
    unsigned shadowCount=0;
    std::array<BoxShadow,boxShadowLimit> textShadows{};
    unsigned textShadowCount=0;
    Outline outline;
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
    BackgroundBox backgroundOrigin=BackgroundBox::Padding,backgroundClip=BackgroundBox::Border;
    BackgroundAttachment backgroundAttachment=BackgroundAttachment::Scroll;
    BoxLength backgroundWidth{},backgroundHeight{};
    float backgroundPositionX=0.f,backgroundPositionY=0.f;
    float backgroundOffsetX=0.f,backgroundOffsetY=0.f;
    bool backgroundFromRight=false,backgroundFromBottom=false;
    int size=16,border=0;
    unsigned fontWeight=400;
    unsigned fontStretch=5;
    FontStyle fontStyle=FontStyle::Normal;
    TextTransform textTransform=TextTransform::None;
    WhiteSpaceMode whiteSpace=WhiteSpaceMode::Normal;
    WordBreak wordBreak=WordBreak::Normal;
    OverflowWrap overflowWrap=OverflowWrap::Normal;
    FontVariantCaps fontVariantCaps=FontVariantCaps::Normal;
    std::uint64_t fontFeatureOn=0,fontFeatureOff=0;
    float borderRadius=0;
    bool borderRadiusPercent=false;
    bool inlineBlock=false,visible=true,pointerEvents=true;
    float opacity=1;
    CursorStyle cursor=CursorStyle::Auto;
    AccentMode accentMode=AccentMode::Auto;
    unsigned accentColor=0;
    unsigned controlAccent(unsigned fallback) const {
        if(accentMode==AccentMode::CurrentColor)return color;
        return accentMode==AccentMode::Color?accentColor:fallback;
    }
    UserSelect userSelect=UserSelect::Auto;
    bool textSelectable=true;
    DomNodeId selectionGroup=0;
    bool pointerTarget() const {return visible&&pointerEvents&&!(flags&Inert);}
    bool textOverflowEllipsis=false;
    OverscrollBehavior overscrollX=OverscrollBehavior::Auto,overscrollY=OverscrollBehavior::Auto;
    ScrollbarWidth scrollbarWidth=ScrollbarWidth::Auto;
    bool customScrollbarColors=false;
    unsigned scrollbarThumb=0,scrollbarTrack=0;
    OverflowMode overflowX=OverflowMode::Visible,overflowY=OverflowMode::Visible;
    bool clipsX() const {return overflowX!=OverflowMode::Visible;}
    bool clipsY() const {return overflowY!=OverflowMode::Visible;}
    bool clipsOverflow() const {return clipsX()||clipsY();}
    bool scrollContainerY() const {return overflowY>=OverflowMode::Hidden;}
    bool wheelScrollY() const {return overflowY>=OverflowMode::Auto;}
    bool strikeThrough=false,overline=false,customDecorationColor=false;
    unsigned decorationColor=0;
    BoxLength decorationThickness,underlineOffset;
    DecorationStyle decorationStyle=DecorationStyle::Solid;
    bool customDecoration() const {return decorationStyle!=DecorationStyle::Solid||customDecorationColor||decorationThickness.unit!=SizeUnit::Auto;}
    bool customUnderline() const {return customDecoration()||underlineOffset.unit!=SizeUnit::Auto;}
    float letterSpacing=0,wordSpacing=0;
    LineHeightKind lineHeightKind=LineHeightKind::Normal;
    float lineHeight=0;
    BoxLength width,height,minWidth,maxWidth,minHeight,maxHeight;
    BoxLength scrollMarginTop,scrollPaddingTop,tabStopLength;
    float tabSpaceCount=8;
    bool smoothScroll=false;
    float aspectRatio=0;
    bool preferIntrinsicRatio=false;
    FlexStyle flex;
    GridStyle grid;
    PositionStyle position;
    InlineAlign inlineAlign=InlineAlign::Baseline;
    BoxLength inlineOffset;
    BoxLength margin[4]{0,0,0,0},padding[4]{0,0,0,0};
    Span directionName{};
    Span font{},fontList{},link{},text{},marker{},name{},placeholder{},optionValue{},value{},formAction{},elementId{},labelFor{},minValue{},maxValue{},stepValue{},image{},imageAlt{};
    ListStyle listStyle=ListStyle::Disc;
    bool listMarkerInside=false,listItem=false,customMarkerContent=false;
    Span listStyleImage{};
    unsigned markerInk=0xff202124,placeholderInk=0xff85828a;
    Span markerImage() const {return kind==Kind::Open&&listItem&&!customMarkerContent?listStyleImage:Span{};}
    unsigned columnSpan=1,rowSpan=1,linkId=0,implicitLabel=0;
    bool fixedTableLayout=false,collapseTableBorders=false,captionBottom=false,hideEmptyCells=false;
    BoxLength tableSpacingX{0},tableSpacingY{0};
    Control control=Control::None;
    TextType textType=TextType::Plain;
    unsigned controlId=0,formId=0,minLength=0,maxLength=4096;
    int tabIndex=0;
    bool hasTabIndex=false;
    FormEncoding formEncoding=FormEncoding::Url;
    bool htmlRtl=false,autoFieldDirection=false;
    bool fileInput=false;
    bool formPost=false,formDialog=false,formValid=true,lazyImage=false,namedAnchor=false;
    bool dialogElement=false,dialogClosed=false,detailsElement=false,detailsOpen=false,summaryElement=false;
    // Used to prove that rebinding an existing layout preserves its inputs.
    bool operator==(const Item& other) const{
        return scrollbarWidth==other.scrollbarWidth&&customScrollbarColors==other.customScrollbarColors&&
            scrollbarThumb==other.scrollbarThumb&&scrollbarTrack==other.scrollbarTrack&&textShadowCount==other.textShadowCount&&textShadows==other.textShadows&&shadowCount==other.shadowCount&&shadows==other.shadows&&outline==other.outline&&position==other.position&&flex==other.flex&&grid==other.grid&&std::tie(kind,domNodeId,parentDomNodeId,flags,color,background,borderColor,objectFit,
                        objectPositionX,objectPositionY,objectOffsetX,objectOffsetY,objectFromRight,objectFromBottom,
                        backgroundKind,gradientColors,gradientPositions,gradientStopCount,gradientAngle,
                        gradientDirection,gradientRepeating,radialCenterX,radialCenterY,radialOffsetX,radialOffsetY,
                        radialRadiusX,radialRadiusY,radialFromRight,radialFromBottom,radialExplicitRadius,radialEllipse,
                        backgroundImage,backgroundRepeat,backgroundSize,backgroundOrigin,backgroundClip,backgroundAttachment,backgroundWidth,backgroundHeight,
                        backgroundPositionX,backgroundPositionY,backgroundOffsetX,backgroundOffsetY,
                        backgroundFromRight,backgroundFromBottom,size,border,fontWeight,fontStretch,fontStyle,textTransform,whiteSpace,wordBreak,overflowWrap,fontVariantCaps,fontFeatureOn,fontFeatureOff,borderRadius,borderRadiusPercent,inlineBlock,visible,pointerEvents,cursor,accentMode,accentColor,userSelect,textSelectable,selectionGroup,opacity,textOverflowEllipsis,overflowX,overflowY,overscrollX,overscrollY,strikeThrough,overline,customDecorationColor,decorationColor,decorationThickness,underlineOffset,decorationStyle,letterSpacing,wordSpacing,lineHeightKind,lineHeight,width,height,minWidth,maxWidth,
                        minHeight,maxHeight,scrollMarginTop,scrollPaddingTop,tabStopLength,tabSpaceCount,smoothScroll,aspectRatio,preferIntrinsicRatio,inlineAlign,inlineOffset,font,fontList,link,text,marker,name,placeholder,optionValue,value,formAction,
                        elementId,labelFor,minValue,maxValue,stepValue,image,imageAlt,listStyle,listMarkerInside,listItem,customMarkerContent,listStyleImage,markerInk,placeholderInk,columnSpan,rowSpan,fixedTableLayout,collapseTableBorders,captionBottom,hideEmptyCells,tableSpacingX,tableSpacingY,linkId,
                        implicitLabel,control,textType,controlId,formId,minLength,maxLength,tabIndex,hasTabIndex,
                        directionName,htmlRtl,autoFieldDirection,formEncoding,fileInput,formPost,formDialog,formValid,lazyImage,namedAnchor,dialogElement,dialogClosed,detailsElement,detailsOpen,summaryElement)==
               std::tie(other.kind,other.domNodeId,other.parentDomNodeId,other.flags,other.color,other.background,
                        other.borderColor,other.objectFit,other.objectPositionX,other.objectPositionY,other.objectOffsetX,
                        other.objectOffsetY,other.objectFromRight,other.objectFromBottom,other.backgroundKind,
                        other.gradientColors,other.gradientPositions,other.gradientStopCount,other.gradientAngle,
                        other.gradientDirection,other.gradientRepeating,other.radialCenterX,other.radialCenterY,
                        other.radialOffsetX,other.radialOffsetY,other.radialRadiusX,other.radialRadiusY,
                        other.radialFromRight,other.radialFromBottom,other.radialExplicitRadius,other.radialEllipse,
                        other.backgroundImage,other.backgroundRepeat,other.backgroundSize,other.backgroundOrigin,other.backgroundClip,other.backgroundAttachment,other.backgroundWidth,
                        other.backgroundHeight,other.backgroundPositionX,other.backgroundPositionY,other.backgroundOffsetX,
                        other.backgroundOffsetY,other.backgroundFromRight,other.backgroundFromBottom,other.size,other.border,other.fontWeight,other.fontStretch,other.fontStyle,other.textTransform,other.whiteSpace,other.wordBreak,other.overflowWrap,other.fontVariantCaps,other.fontFeatureOn,other.fontFeatureOff,
                        other.borderRadius,other.borderRadiusPercent,other.inlineBlock,other.visible,other.pointerEvents,other.cursor,other.accentMode,other.accentColor,other.userSelect,other.textSelectable,other.selectionGroup,other.opacity,other.textOverflowEllipsis,other.overflowX,other.overflowY,other.overscrollX,other.overscrollY,other.strikeThrough,other.overline,other.customDecorationColor,other.decorationColor,other.decorationThickness,other.underlineOffset,other.decorationStyle,other.letterSpacing,other.wordSpacing,other.lineHeightKind,other.lineHeight,
                        other.width,other.height,other.minWidth,other.maxWidth,other.minHeight,other.maxHeight,other.scrollMarginTop,other.scrollPaddingTop,other.tabStopLength,other.tabSpaceCount,other.smoothScroll,other.aspectRatio,other.preferIntrinsicRatio,other.inlineAlign,other.inlineOffset,other.font,other.fontList,
                        other.link,other.text,other.marker,other.name,other.placeholder,other.optionValue,other.value,
                        other.formAction,other.elementId,other.labelFor,other.minValue,other.maxValue,other.stepValue,
                        other.image,other.imageAlt,other.listStyle,other.listMarkerInside,other.listItem,other.customMarkerContent,other.listStyleImage,other.markerInk,other.placeholderInk,other.columnSpan,other.rowSpan,other.fixedTableLayout,other.collapseTableBorders,other.captionBottom,other.hideEmptyCells,other.tableSpacingX,other.tableSpacingY,other.linkId,other.implicitLabel,
                        other.control,other.textType,other.controlId,other.formId,other.minLength,other.maxLength,
                        other.tabIndex,other.hasTabIndex,other.directionName,other.htmlRtl,other.autoFieldDirection,other.formEncoding,other.fileInput,other.formPost,other.formDialog,other.formValid,other.lazyImage,other.namedAnchor,
                        other.dialogElement,other.dialogClosed,other.detailsElement,other.detailsOpen,other.summaryElement)&&
               margin[0]==other.margin[0]&&margin[1]==other.margin[1]&&margin[2]==other.margin[2]&&margin[3]==other.margin[3]&&
               padding[0]==other.padding[0]&&padding[1]==other.padding[1]&&padding[2]==other.padding[2]&&padding[3]==other.padding[3];
    }
};
constexpr unsigned fontFaceLimit=48,fontSourceLimit=6,fontRangeLimit=32;
constexpr size_t fontTransferLimit=2u<<20,fontDecodedLimit=8u<<20,fontDocumentBudget=budget::pageFonts*budget::MiB;
enum class FontContainer : unsigned char { Any, Woff, Woff2, OpenType };
enum class FontDisplay : unsigned char { Auto, Block, Swap, Fallback, Optional };
struct FontRange {
    std::uint32_t first=0,last=0x10ffff;
    bool operator==(const FontRange&) const=default;
};
struct FontSource {
    Span url;
    FontContainer format=FontContainer::Any;
    bool operator==(const FontSource&) const=default;
};
struct FontFaceRule {
    Span family;
    unsigned minWeight=400,maxWeight=400,minStretch=5,maxStretch=5;
    FontStyle style=FontStyle::Normal;
    FontDisplay display=FontDisplay::Auto;
    unsigned sourceCount=0,rangeCount=0;
    std::array<FontSource,fontSourceLimit> sources{};
    std::array<FontRange,fontRangeLimit> ranges{};
    bool operator==(const FontFaceRule&) const=default;
};
enum RenderDirty : unsigned { StyleDirty=1, LayoutDirty=2, PaintDirty=4 };
struct Meta {
    std::uint64_t styleMicros=0;
    unsigned html=0,complete=0,limited=0,count=0,used=0,domCount=0;
    Span title{},icon{},encoding{};
    unsigned frameSlots=0,pendingStyles=0,styleRound=0,styleBytesLeft=stylesheetBudget,fontCount=0;
    Span sheets[sheetLimit]{};
};
struct Packet {
    Meta meta;
    DomNodeRecord domNodes[domNodeLimit];
    Item items[itemLimit];
    FontFaceRule fonts[fontFaceLimit];
    wchar_t text[charLimit];
};
struct Layout;
struct WebFont;
struct ImageData {unsigned width=0,height=0;std::vector<std::uint32_t> pixels;};
struct TextPoint { unsigned item=0,offset=0; };
struct Document {
    std::shared_ptr<DomListeners> listeners;
    DomListeners& events(){
        if(!listeners)listeners=std::make_shared<DomListeners>();
        return *listeners;
    }
    bool dispatch(DomNodeId node,DomEventType type) const {
        auto handlers=listeners;
        return !handlers||handlers->dispatch(domEventPath(node),type);
    }
    Meta meta;
    std::wstring text,title,icon;
    // Indexed by stable DOM ID; record 0 and unoccupied IDs are empty.
    std::vector<DomNodeRecord> domNodes;
    std::vector<DomMutation> domMutations;
    std::vector<Item> items;
    std::vector<FontFaceRule> fontFaces;
    std::unordered_map<std::wstring,std::shared_ptr<const WebFont>> webFonts;
    std::unordered_map<std::wstring,unsigned> fontLoadTimes;
    unsigned fontRevision=0;
    bool fontsDirty=true;
    std::unordered_map<DomNodeId,unsigned> linkItemsByNode;
    std::unordered_map<DomNodeId,std::wstring> formValues;
    std::unordered_map<DomNodeId,FileSelection> formFiles;
    // Both the select key and selected option value use stable DOM node IDs.
    std::unordered_map<DomNodeId,DomNodeId> formSelections;
    std::unordered_map<std::wstring,std::shared_ptr<const ImageData>> images;
    unsigned focusedControl=~0u;
    unsigned focusedLink=0;
    DomNodeId focusedNode=0;
    TextPoint selectionAnchor{},selectionFocus{};
    bool hasSelection=false;
    std::wstring findQuery;
    bool findActive=false;
    std::shared_ptr<Layout> layout, staleLayout;
    bool pendingFormReflow=false;
    unsigned renderDirty=StyleDirty|LayoutDirty|PaintDirty;
    std::uint64_t layoutMicros=0,paintMicros=0;
    // Keep old fragments for local changes that leave the item buffer in place.
    void invalidateLayout(){
        renderDirty|=LayoutDirty|PaintDirty;
        if(layout)staleLayout=std::move(layout);
        fontsDirty=true;
    }
    std::shared_ptr<const Document> previousLayout;
    const DomNodeRecord* domNode(DomNodeId id) const {
        return id&&id<domNodes.size()&&domNodes[id].id==id?&domNodes[id]:nullptr;
    }
    const Item* rootElement() const {
        for(const auto& item:items){
            if(item.kind!=Kind::Open)continue;
            const auto node=domNode(item.domNodeId);
            const auto parent=node?domNode(node->parent):nullptr;
            return parent&&parent->kind==DomNodeKind::Document?&item:nullptr;
        }
        return nullptr;
    }
    template<class Visitor>
    bool walkDomSubtree(DomNodeId root,Visitor&& visitor) const{
        unsigned visited=0;
        auto walk=[&](auto&& self,DomNodeId id,unsigned depth)->bool{
            auto node=domNode(id);
            if(!node||depth>domDepthLimit||++visited>domNodeLimit)return false;
            visitor(*node);
            auto child=node->firstChild;
            for(unsigned sibling=0;child&&sibling<domNodeLimit;++sibling){
                auto current=domNode(child);
                if(!current||current->parent!=id)return false;
                auto next=current->nextSibling;
                if(!self(self,child,depth+1))return false;
                child=next;
            }
            return child==0;
        };
        return walk(walk,root,0);
    }
    std::vector<DomNodeId> domEventPath(DomNodeId target) const {
        std::vector<DomNodeId> path;
        if(auto node=domNode(target);node&&node->kind==DomNodeKind::Text){
            if(!node->parent||!domNode(node->parent))return path;
            target=node->parent;
        }
        for(unsigned depth=0;target&&depth<=domDepthLimit;++depth){
            auto node=domNode(target);
            if(!node)break;
            path.push_back(target);
            if(!node->parent)break;
            target=node->parent;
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
std::wstring rangeNumberText(double);
RangeState rangeState(const Document&,const Item&);
bool setRangeValue(Document&,const Item&,double);
class Parser {
    struct State;
    std::unique_ptr<State> state;
public:
    Parser(std::wstring_view url,std::wstring_view mime,float density=1.f,float viewportWidth=1280.f,float viewportHeight=720.f);
    ~Parser();
    bool feed(std::string_view chunk,bool last);
    void apply(const Sheets&);
    void setViewport(float density,float viewportWidth,float viewportHeight);
    void snapshot(Packet& output);
#ifdef BROWSER_SMOKE_TEST
    unsigned taskDelay() const;
    bool runTask();
#endif
};
bool decodeIcon(const char*,unsigned,std::uint32_t*);
bool decodeImage(const char*,unsigned,ImageData&);
bool decodeSvgImage(const char*,unsigned,ImageData&);
bool supportsImageMime(std::wstring_view);
}
