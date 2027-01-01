#pragma once
#include "../engine/document.h"
#include <d2d1.h>
#include <dwrite_1.h>
#include <wrl/client.h>
#include <optional>

namespace web {
using Microsoft::WRL::ComPtr;

// A layout borrows its document's items. Rebind those pointers before
// reusing geometry with an equivalent snapshot.
struct Run {
    DWRITE_TEXT_RANGE range;
    const Item* item;
    float objectWidth=0,objectHeight=0,baseline=0;
    float imageLeft=0,imageTop=0,imageWidth=0,imageHeight=0;
    std::array<float,4> margin{};
    size_t inlineBox=0,inlineEndBox=0,inlineFirstLine=0,inlineEndLine=0;
    bool imageMarker=false,textMarker=false;
    bool edgeAligned() const {
        return object()&&!imageMarker&&(item->inlineAlign==InlineAlign::Top||item->inlineAlign==InlineAlign::Bottom);
    }
    bool object() const {return imageMarker||item->kind==Kind::Image||inlineEndBox!=0;}
};
struct LineBox {
    DWRITE_TEXT_RANGE range;
    float top,height,baseline;
};
struct Line {
    float x,y,height,width;
    unsigned alignmentFlags;
    ComPtr<IDWriteTextLayout> layout;
    std::vector<Run> runs;
    std::wstring text;
    std::vector<LineBox> lineBoxes;
    size_t owner=size_t(-1);
    bool ellipsis=false;
    std::optional<D2D1_RECT_F> objectBounds(const Run& run) const;
};
struct Box {
    float x,y,width,height;
    const Item* style;
    bool expanded=false;
    std::array<float,4> padding{},margin{};
    bool hideEmptyCell=false;
};

// Process the same stream for layout and tab order, including before first paint.
struct DisclosureVisibility {
    struct Scope {DomNodeId id;bool parentVisible,open;};
    std::vector<Scope> stack;
    bool visible=true;
    DomNodeId hiddenDialog=0;
    bool visit(const Item& item){
        if(hiddenDialog){
            if(item.dialogElement&&item.kind==Kind::Close&&item.domNodeId==hiddenDialog)hiddenDialog=0;
            return false;
        }
        if(item.dialogElement&&item.dialogClosed&&item.kind==Kind::Open){
            hiddenDialog=item.domNodeId;
            return false;
        }
        if(item.detailsElement&&item.kind==Kind::Open){
            stack.push_back({item.domNodeId,visible,item.detailsOpen});
            visible=visible&&item.detailsOpen;
            return stack.back().parentVisible;
        }
        if(stack.empty())return visible;
        const auto& scope=stack.back();
        if(item.detailsElement&&item.kind==Kind::Close&&item.domNodeId==scope.id){
            visible=scope.parentVisible;
            stack.pop_back();
        }else if(item.summaryElement&&item.parentDomNodeId==scope.id){
            if(item.kind==Kind::Open)visible=scope.parentVisible;
            if(item.kind==Kind::Close){
                visible=scope.parentVisible&&scope.open;
                return scope.parentVisible;
            }
        }
        return visible;
    }
};

// Preorder block tree. Each node owns a range in the fragment lists.
struct LayoutBlock {
    static constexpr size_t root=size_t(-1);
    size_t parent=root, firstItem=0, endItem=0, endBox=0;
    size_t firstLine=0, endLine=0, characters=0;
    float parentX=0, parentWidth=0, parentHeight=0;
    float entryY=0, exitY=0, bottom=0;
    bool reusable=false,sharedTop=false;
    float incomingMargin=0,outgoingMargin=0;
    std::uint64_t identity=0;
};

struct PaintPass {
    std::vector<size_t> boxes,lines;
    enum class Kind { Draw, PushOpacity, PopOpacity, Scrollbars, TableBorders };
    Kind kind=Kind::Draw;
    float opacity=1;
};
std::optional<float> positionInset(BoxLength length,float basis,float viewportWidth,float viewportHeight);

struct Layout {
private:
    struct GradientKey {
        std::array<unsigned,gradientStopLimit> colors{};
        std::array<float,gradientStopLimit> positions{};
        unsigned count=0;
        bool repeating=false;
        bool operator==(const GradientKey&) const=default;
    };
    struct GradientHash {
        size_t operator()(const GradientKey& key) const noexcept {
            auto hash=std::hash<unsigned>{}(key.count);
            hash^=std::hash<bool>{}(key.repeating)+0x9e3779b9+(hash<<6)+(hash>>2);
            for(unsigned i=0;i<key.count;++i){
                hash^=std::hash<unsigned>{}(key.colors[i])+0x9e3779b9+(hash<<6)+(hash>>2);
                hash^=std::hash<float>{}(key.positions[i])+0x9e3779b9+(hash<<6)+(hash>>2);
            }
            return hash;
        }
    };
public:
    float width=0,height=0,viewportHeight=0,scale=1;
    bool orderedLines=true,hasCursorStyles=false;
    unsigned generation=0,fontRevision=0;
    std::vector<std::shared_ptr<const WebFont>> fontLeases;
    std::vector<Box> boxes;
    std::vector<LayoutBlock> blocks;
    size_t reusedBlocks=0;
    std::vector<Line> lines;
    std::vector<size_t> boxPaintOrder,linePaintOrder;

    void build(const Document& doc,float available,float visibleHeight,float factor,const Document* previous,
               const Layout* local=nullptr);
    float damageStart(const Document& previous,const Document& current) const;
    bool sameInput(const Document& a,const Document& b) const;
    std::shared_ptr<Layout> rebindItems(const Document& previous,const Document& current) const;
    std::optional<D2D1_RECT_F> clipBounds(const Document& doc,DomNodeId id,bool includeSelf=false) const;
    bool pointVisible(const Document& doc,DomNodeId id,float x,float y,bool includeSelf=false) const;
    bool hasScrollPositioning() const {return scrollPositioned;}
    void syncPosition(float scrollY);
    enum class WheelResult { Unhandled, Scrolled, Contained };
    WheelResult scrollContainerAt(const Document& doc,float x,float y,float delta,bool horizontal);
    struct ScrollbarGeometry {D2D1_RECT_F track,thumb;float travel;};
    struct ViewportScrollbar {ScrollbarGeometry geometry;unsigned trackColor,thumbColor;};
    std::optional<ViewportScrollbar> viewportScrollbar(const Document& doc,float offset) const;
    void paintViewportScrollbar(const Document& doc,float offset);
    struct ScrollbarDrag {size_t container;bool horizontal;float anchor;};
    std::optional<ScrollbarDrag> scrollbarAt(const Document& doc,float x,float y) const;
    bool dragScrollbar(const ScrollbarDrag& drag,float x,float y);
    std::optional<float> scrollToFragment(const Document& doc,const Item& item);
    void inheritScroll(const Layout& previous);
    const Item* topHit(const Document& doc,float x,float y,bool unstacked=false) const;
    bool acceptsHit(const Document& doc,const Item* hit,const Item& candidate) const;
    std::vector<PaintPass> paintPasses;
    void prepareImages(const Document& doc);
    void paint(const Document& doc,float first,float last,float viewportOffset);

private:
    struct FragmentOrigin {float x=0,y=0;};
    struct PositionedBox {
        FragmentOrigin origin,shift;
        size_t containing=LayoutBlock::root;
        bool fixed=false,clipped=false,localScroll=false;
    };
    std::vector<PositionedBox> positioned;
    std::vector<FragmentOrigin> lineOrigins;
    std::unordered_map<DomNodeId,size_t> fixedNodes;
    bool scrollPositioned=false;
    struct ScrollContainer {size_t box;float minX,maxX,maxY;FragmentOrigin offset;};
    static std::optional<ScrollbarGeometry> makeScrollbar(D2D1_RECT_F track,bool horizontal,float range,float offset);
    std::optional<ScrollbarGeometry> scrollbarGeometry(const ScrollContainer& scroll,bool horizontal) const;
    bool setContainerOffset(ScrollContainer& scroll,bool horizontal,float offset);
    std::vector<ScrollContainer> scrollContainers;
    std::vector<FragmentOrigin> containerOffsets;
    float positionScroll=-1.f;
    void finishPositioning(float flowBottom);
    struct CollapsedTable {size_t box;std::vector<size_t> cells;};
    std::vector<CollapsedTable> collapsedTables;
    std::vector<bool> collapsedCellBorders;
    void indexCollapsedTables();
    void buildPaintPasses();
    unsigned paper=0xffffffff;
    size_t paperBox=LayoutBlock::root;
    std::unordered_map<DomNodeId,D2D1_RECT_F> overflowClips;
    ComPtr<IDWriteTextFormat> truncated;
    std::unordered_map<unsigned,ComPtr<ID2D1SolidColorBrush>> colors;
    std::unordered_map<GradientKey,ComPtr<ID2D1GradientStopCollection>,GradientHash> gradients;
    std::unordered_map<std::wstring,ComPtr<ID2D1Bitmap>> imageBitmaps;
    std::unordered_map<std::wstring,std::array<ComPtr<ID2D1BitmapBrush>,3>> backgroundBrushes;

    static bool independentItem(const Item& item);
    static bool matchesSubtree(const Document& previous,const Document& doc,const LayoutBlock& block,
                               size_t index,size_t& comparisons);
    void appendSubtree(const Document& previous,const Document& doc,const Layout& oldLayout,
                       size_t oldIndex,size_t index,size_t parent,float delta);
    void indexOverflowClips();
    ID2D1SolidColorBrush* brush(unsigned value);
    ComPtr<ID2D1GradientStopCollection> gradientStops(const Item& style);
    ID2D1BitmapBrush* backgroundBrush(const std::wstring& url,BackgroundRepeat repeat);
    void paintBackgroundImage(const Document& doc,const Item& style,D2D1_RECT_F origin,D2D1_RECT_F clip,float first,float last);
    void paintGradient(const Item& style,D2D1_RECT_F origin,D2D1_RECT_F clip);
};

std::wstring displayText(const Document& doc,const Item& item);
} // namespace web
