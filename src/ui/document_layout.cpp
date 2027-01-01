#include "../engine/text_direction.h"
#include "../engine/html_select.h"
#include "document_layout.h"
#include "document_graphics.h"
#include "../engine/web_font.h"
#include "flex_layout.h"
#include "grid_layout.h"
#include <algorithm>
#include <atomic>
#include <climits>
#include <limits>
#include <numeric>
#include <cmath>
#include <unordered_set>

namespace web {
namespace {
struct SuspendedFlow {
    std::wstring text;
    std::vector<Run> runs;
    float y=0;
    std::array<float,4> margin{};
    bool detached=false;
};
struct Frame {
    float x,width;
    size_t box;
    const Item* style;
    float contentHeight=-1,minHeight=0,maxHeight=1e9f,verticalEdges=0;
    unsigned columns=0;
    bool tableRtl=false;
    float rowTop=0,rowBottom=0;
    std::vector<size_t> cells{};
    const std::vector<float>* columnEdges=nullptr;
    float columnSpacing=0,rowSpacing=0;
    bool collapsedTable=false,trackCellContent=false,visibleContent=false;
    float bottom=-std::numeric_limits<float>::infinity();
    size_t firstCharacter=0;
    float previousMargin=0,bottomMargin=0;
    std::unique_ptr<FlexLayout> flex{};
    std::unique_ptr<GridLayout> grid{};
    std::unique_ptr<SuspendedFlow> inlineFlow{};
    bool sharedTop=false,shareBottom=false;
};
struct TableTracks {
    struct Cell {unsigned column=0;size_t lastRow=0;};
    std::vector<unsigned> columns;
    std::vector<Cell> cells;
    std::unordered_map<size_t,std::vector<size_t>> firstRows,columnHints,tableCells;
};

TableTracks planTableTracks(const Document& doc){
    struct Row {size_t item;DomNodeId group;std::vector<size_t> cells;};
    struct TablePlan {size_t item;std::vector<Row> rows;std::vector<size_t> columns;};
    constexpr size_t noScope=std::numeric_limits<size_t>::max();
    struct Scope {size_t table=noScope,row=noScope;};
    std::vector<Scope> stack(1);
    std::vector<TablePlan> tables;
    DisclosureVisibility disclosure;
    for(size_t i=0;i<doc.items.size();++i){
        const auto& item=doc.items[i];
        if(!disclosure.visit(item))continue;
        if(item.kind==Kind::Close){
            if(stack.size()>1)stack.pop_back();
        }else if(item.kind==Kind::Open){
            auto scope=stack.back();
            if(item.flags&Table){
                scope={tables.size(),noScope};
                tables.push_back({i,{},{}});
            }else if(scope.table!=noScope){
                auto& rows=tables[scope.table].rows;
                if(item.flags&TableRow){
                    scope.row=rows.size();
                    rows.push_back({i,item.parentDomNodeId,{}});
                }else if((item.flags&TableCell)&&scope.row!=noScope){
                    rows[scope.row].cells.push_back(i);
                    scope.row=noScope;
                }
            }
            stack.push_back(scope);
        }else if(item.kind==Kind::TableColumn&&stack.back().table!=noScope)
            tables[stack.back().table].columns.push_back(i);
    }
    TableTracks result;
    result.columns.resize(doc.items.size());
    result.cells.resize(doc.items.size());
    for(auto& table:tables){
        const auto& rows=table.rows;
        auto& columns=result.columns[table.item];
        for(auto index:table.columns)columns+=doc.items[index].columnSpan;
        for(size_t first=0;first<rows.size();){
            size_t end=first+1;
            while(end<rows.size()&&rows[end].group==rows[first].group)++end;
            std::vector<size_t> occupied;
            for(size_t row=first;row<end;++row){
                unsigned column=0;
                for(auto index:rows[row].cells){
                    const auto& cell=doc.items[index];
                    for(;;){
                        auto blocked=column;
                        while(blocked<column+cell.columnSpan&&
                              (blocked>=occupied.size()||occupied[blocked]<=row))++blocked;
                        if(blocked==column+cell.columnSpan)break;
                        column=blocked+1;
                    }
                    const auto span=cell.rowSpan?std::min<size_t>(cell.rowSpan,end-row):end-row;
                    const auto next=column+cell.columnSpan;
                    if(next>occupied.size())occupied.resize(next);
                    std::fill(occupied.begin()+column,occupied.begin()+next,row+span);
                    result.cells[index]={column,rows[row+span-1].item};
                    result.tableCells[table.item].push_back(index);
                    column=next;
                    columns=std::max(columns,column);
                }
            }
            first=end;
        }
        if(!rows.empty())
            result.firstRows.emplace(table.item,std::move(table.rows.front().cells));
        if(!table.columns.empty())
            result.columnHints.emplace(table.item,std::move(table.columns));
    }
    return result;
}

float resolve(BoxLength length,float basis,float viewportWidth,float viewportHeight,float fallback,float minimum=0.f){
    return resolveBoxLength(length,basis,viewportWidth,viewportHeight,fallback,minimum);
}
struct BoxDimensions {
    std::array<float,4> margin{},padding{};
    float horizontalEdges=0,verticalEdges=0;
    float width=0,height=-1,minHeight=0,maxHeight=1e9f,minWidth=0,maxWidth=1e9f;
    float ratio=0,ratioWidthEdges=0,ratioHeightEdges=0;
    bool widthFromRatio=false,heightFromRatio=false;

    float ratioHeight() const {
        return std::clamp((width+ratioWidthEdges)/ratio-ratioHeightEdges,minHeight,std::clamp(8192.f,minHeight,maxHeight));
    }
    float ratioWidth() const {
        return std::clamp((height+ratioHeightEdges)*ratio-ratioWidthEdges,minWidth,std::clamp(8192.f,minWidth,maxWidth));
    }
};

BoxDimensions measureBox(const Document& doc,const Item& item,const Frame& parent,
                         float viewportWidth,float viewportHeight,bool replaced,float optionWidth=-1){
    BoxDimensions box;
    auto resolveLength=[&](BoxLength value,float basis,float fallback,float minimum=0.f){
        return resolve(value,basis,viewportWidth,viewportHeight,fallback,minimum);
    };
    for(size_t side=0;side<4;++side){
        // CSS percentages on all four edges use the containing inline size.
        box.margin[side]=resolveLength(item.margin[side],parent.width,0.f,-8192.f);
        box.padding[side]=resolveLength(item.padding[side],parent.width,0.f);
    }
    box.horizontalEdges=2*item.border+box.padding[1]+box.padding[3];
    box.verticalEdges=2*item.border+box.padding[0]+box.padding[2];
    const float widthEdges=item.flags&BorderBox?box.horizontalEdges:0.f;
    const float heightEdges=item.flags&BorderBox?box.verticalEdges:0.f;
    auto content=[&](BoxLength value,float basis,float fallback,float edges){
        float resolved=resolveLength(value,basis,-1.f);
        return resolved<0?fallback:std::max(0.f,resolved-edges);
    };
    const float available=std::max(0.f,parent.width-box.margin[1]-box.margin[3]-box.horizontalEdges);
    const float minWidth=content(item.minWidth,parent.width,0.f,widthEdges);
    const float maxWidth=std::max(minWidth,content(item.maxWidth,parent.width,1e9f,widthEdges));
    box.minWidth=minWidth;
    box.maxWidth=maxWidth;
    box.minHeight=content(item.minHeight,parent.contentHeight,0.f,heightEdges);
    box.maxHeight=std::max(box.minHeight,content(item.maxHeight,parent.contentHeight,1e9f,heightEdges));
    box.width=content(item.width,parent.width,optionWidth,widthEdges);
    box.height=content(item.height,parent.contentHeight,-1.f,heightEdges);
    box.ratio=item.aspectRatio;
    box.ratioWidthEdges=widthEdges;
    box.ratioHeightEdges=heightEdges;
    if(replaced){
        bool hasIntrinsicRatio=false;
        float intrinsicWidth=300.f,intrinsicHeight=150.f;
        if(auto image=doc.images.find(std::wstring(doc.read(item.image)));image!=doc.images.end()&&image->second){
            intrinsicWidth=float(image->second->width);
            intrinsicHeight=float(image->second->height);
            hasIntrinsicRatio=intrinsicWidth>0&&intrinsicHeight>0;
        }
        // Loaded images keep their natural size unless CSS constrains it.
        // Only shrink the temporary fallback while intrinsic data is missing.
        const float preferredWidth=hasIntrinsicRatio?intrinsicWidth:std::min(intrinsicWidth,available);
        if(box.ratio>0&&!(item.preferIntrinsicRatio&&hasIntrinsicRatio)){
            if(box.width<0&&box.height<0)box.width=preferredWidth;
        }else{
            box.ratio=0;
            const float ratio=std::max(1.f,intrinsicWidth)/std::max(1.f,intrinsicHeight);
            if(box.width<0&&box.height<0){
                const float lower=std::max(minWidth,box.minHeight*ratio);
                const float upper=std::min(maxWidth,box.maxHeight*ratio);
                box.width=lower<=upper?std::clamp(preferredWidth,lower,upper):
                    std::clamp(lower,minWidth,maxWidth);
                box.height=box.width/ratio;
            }else if(box.width<0){
                box.height=std::clamp(box.height,box.minHeight,box.maxHeight);
                box.width=box.height*ratio;
            }else if(box.height<0){
                box.width=std::clamp(box.width,minWidth,maxWidth);
                box.height=box.width/ratio;
            }
        }
    }
    if(box.height>=0)box.height=std::clamp(box.height,box.minHeight,box.maxHeight);
    if(box.ratio>0&&box.width<0&&box.height>=0&&item.width.intrinsic==IntrinsicSize::None){
        box.widthFromRatio=true;
        box.width=box.ratioWidth();
    }
    box.width=std::clamp(box.width<0?available:box.width,minWidth,maxWidth);
    if(box.ratio>0&&box.height<0){
        box.heightFromRatio=true;
        box.height=box.ratioHeight();
    }
    return box;
}

float collapseMargins(float first,float second){
    return std::max({0.f,first,second})+std::min({0.f,first,second});
}

bool canCollapseSibling(const Item& item){
    return !item.position.outOfFlow()&&!(item.flags&(Table|TableRow|TableCell))&&item.control==Control::None&&
        !item.image.length&&!item.imageAlt.length;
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
        const float ascent=std::max(0.f,baseline),descent=std::max(0.f,height-baseline);
        metrics={std::max(0.f,width),ascent+descent,ascent,FALSE};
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
void setInlineMetrics(IDWriteTextLayout& layout,const Run& run,float height,float baseline){
    auto object=new ImageInlineObject(run.objectWidth,height,baseline);
    layout.SetInlineObject(object,run.range);
    object->Release();
}

// Wrap using the actual widths first. Top/bottom boxes then grow only their
// own visual row, without pushing the baseline of adjacent text in both directions.
void alignRowEdges(IDWriteTextLayout& layout,const std::vector<Run>& runs,float lineHeight){
    UINT32 count=0;
    layout.GetLineMetrics(nullptr,0,&count);
    if(!count)return;
    std::vector<DWRITE_LINE_METRICS> rows(count);
    if(FAILED(layout.GetLineMetrics(rows.data(),count,&count)))return;
    size_t index=0;
    UINT32 end=0;
    for(const auto& row:rows){
        end+=row.length;
        const Run* anchor=nullptr;
        float top=0,bottom=0;
        while(index<runs.size()&&runs[index].range.startPosition<end){
            const auto& run=runs[index++];
            if(!run.edgeAligned())continue;
            anchor=&run;
            auto& extent=run.item->inlineAlign==InlineAlign::Top?top:bottom;
            extent=std::max(extent,run.objectHeight);
        }
        if(!anchor)continue;
        float height=std::max(row.height,lineHeight);
        float baseline=row.baseline+(height-row.height)*.5f;
        height=std::max(height,top);
        baseline+=std::max(0.f,bottom-height);
        setInlineMetrics(layout,*anchor,std::max(height,bottom),baseline);
    }
}
} // namespace

std::wstring displayText(const Document& doc,const Item& item){
    if(item.fileInput){
        auto file=doc.formFiles.find(item.domNodeId);
        if(file!=doc.formFiles.end())return file->second.name;
    }
    auto value=doc.read(item.text);
    std::wstring result;
    if(item.control==Control::Select&&!(item.flags&SelectOption)){
        if(item.flags&Multiple){
            bool first=true;
            for(auto i:selectOptionIndices(doc,item.controlId)){
                const auto& option=doc.items[i];
                if(!(option.flags&Checked))continue;
                if(!first)result+=L", ";
                result+=doc.read(option.text);
                first=false;
                if(result.size()>512){result.resize(509);result+=L"...";break;}
            }
        }else{
            auto current=doc.formSelections.find(item.domNodeId);
            bool found=false;
            if(current!=doc.formSelections.end())for(auto i:selectOptionIndices(doc,item.controlId)){
                if(doc.items[i].domNodeId!=current->second)continue;
                result=doc.read(doc.items[i].text);
                found=true;
                break;
            }
            if(!found)result=value;
        }
    }else if(item.control!=Control::Text)result=value;
    else if(auto current=doc.formValues.find(item.domNodeId);current==doc.formValues.end())result=value;
    else if(current->second.empty())result=doc.read(item.placeholder);
    else if(item.flags&Password)result.assign(current->second.size(),L'\u2022');
    else result=current->second;
    return transformedText(std::move(result),item.textTransform);
}

std::optional<D2D1_RECT_F> Line::objectBounds(const Run& run) const{
    DWRITE_HIT_TEST_METRICS hit{};
    float hitX=0,hitY=0;
    if(FAILED(layout->HitTestTextPosition(run.range.startPosition,FALSE,&hitX,&hitY,&hit)))return {};
    auto row=std::upper_bound(lineBoxes.begin(),lineBoxes.end(),run.range.startPosition,
        [](UINT32 position,const LineBox& box){return position<box.range.startPosition;});
    float top=hit.top;
    if(row!=lineBoxes.begin()){
        --row;
        if(run.range.startPosition-row->range.startPosition<row->range.length){
            if(run.edgeAligned())
                top=row->top+(run.item->inlineAlign==InlineAlign::Bottom?row->height-run.objectHeight:0.f);
            else top=row->top+row->baseline-run.baseline;
        }
    }
    const float left=x+hit.left;
    top+=y;
    return D2D1_RECT_F{left,top,left+run.objectWidth,top+run.objectHeight};
}

void Layout::indexOverflowClips(){
    overflowClips.clear();
    for(const auto& box:boxes)if(box.style->clipsOverflow()&&box.style->domNodeId){
        const float edge=std::max(0.f,float(box.style->border));
        const bool x=box.style->clipsX(),y=box.style->clipsY();
        constexpr float unbounded=1e9f;
        overflowClips.try_emplace(box.style->domNodeId,D2D1::RectF(
            x?box.x+edge:-unbounded,y?box.y+edge:-unbounded,
            x?std::max(box.x+edge,box.x+box.width-edge):unbounded,
            y?std::max(box.y+edge,box.y+box.height-edge):unbounded));
    }
}

std::optional<D2D1_RECT_F> Layout::clipBounds(const Document& doc,DomNodeId id,bool includeSelf) const{
    std::optional<D2D1_RECT_F> result;
    auto node=doc.domNode(id);
    if(!node)return result;
    if(!includeSelf&&fixedNodes.contains(id))return result;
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
        if(fixedNodes.contains(current))break;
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
    fontRevision=doc.fontRevision;
    hasCursorStyles=std::any_of(doc.items.begin(),doc.items.end(),[](const Item& item){
        return item.cursor!=CursorStyle::Auto;
    });
    for(const auto& [key,font]:doc.webFonts)if(font)fontLeases.push_back(font);
    auto& graphics=documentGraphics();
    width=available;viewportHeight=visibleHeight;scale=factor;generation=graphics.generation;
    if(!graphics.documentFormat){
        if(FAILED(graphics.write->CreateTextFormat(L"Times New Roman",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,16,L"fa-IR",&graphics.documentFormat)))return;
        graphics.documentFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    }
    auto format=graphics.documentFormat.Get();
    if(doc.meta.limited)truncated=graphics.documentFormat;
    TableTracks tableTracks;
    std::unordered_map<size_t,std::vector<size_t>> spanningCellsEndingAt;
    std::unordered_map<size_t,std::vector<float>> tableColumnEdges;
    std::vector<Frame> stack;
    stack.push_back({0,width,0,nullptr});
    std::vector<size_t> blockEnds;
    size_t intrinsicBudget=itemLimit*8;
    size_t flexDepth=0,gridDepth=0,positionDepth=0,scrollDepth=0;
    bool hasCoupledLayout=false;
    float y=0,extent=0;
    struct IntrinsicRun {float width=0,minWidth=0,height=0;bool visible=false;};
    std::vector<std::optional<IntrinsicRun>> intrinsicRuns;
    auto setTabStop=[&](IDWriteTextLayout& layout,const Item& style){
        float stop=0;
        if(style.tabStopLength.unit!=SizeUnit::Auto)
            stop=resolve(style.tabStopLength,0.f,width,viewportHeight,0.f);
        else if(style.tabSpaceCount>0){
            float advance=style.size*.25f;
            ComPtr<IDWriteTextLayout> space;
            if(SUCCEEDED(graphics.write->CreateTextLayout(L" ",1,format,8192.f,256.f,&space))){
                constexpr DWRITE_TEXT_RANGE range{0,1};
                space->SetFontSize(float(style.size),range);
                applyDocumentFont(*space.Get(),doc,style,L" ",range);
                const auto weight=std::max(style.fontWeight,(style.flags&Bold)?700u:1u);
                space->SetFontWeight(static_cast<DWRITE_FONT_WEIGHT>(std::clamp(weight,1u,999u)),range);
                space->SetFontStretch(static_cast<DWRITE_FONT_STRETCH>(std::clamp(style.fontStretch,1u,9u)),range);
                auto shape=style.fontStyle;
                if(shape==FontStyle::Normal&&(style.flags&Italic))shape=FontStyle::Italic;
                space->SetFontStyle(shape==FontStyle::Italic?DWRITE_FONT_STYLE_ITALIC:
                    shape==FontStyle::Oblique?DWRITE_FONT_STYLE_OBLIQUE:DWRITE_FONT_STYLE_NORMAL,range);
                DWRITE_TEXT_METRICS metrics{};
                if(SUCCEEDED(space->GetMetrics(&metrics)))advance=metrics.widthIncludingTrailingWhitespace;
            }
            stop=style.tabSpaceCount*std::max(0.f,advance+style.letterSpacing+style.wordSpacing);
        }
        // DirectWrite requires a positive tab stop even for CSS tab-size: 0.
        layout.SetIncrementalTabStop(std::clamp(stop,.01f,8192.f));
    };
    auto measureRun=[&](size_t index){
        const auto& part=doc.items[index];
        auto text=displayText(doc,part);
        IntrinsicRun result;
        result.visible=text.find_first_not_of(L" \t\r\n")!=text.npos;
        if(!text.empty()){
            ComPtr<IDWriteTextLayout> measure;
            if(SUCCEEDED(graphics.write->CreateTextLayout(text.data(),UINT32(text.size()),format,
                100000.f,100000.f,&measure))){
                DWRITE_TEXT_RANGE range{0,UINT32(text.size())};
                measure->SetFontSize(float(part.size),range);
                applyDocumentFont(*measure.Get(),doc,part,text,range);
                measure->SetFontWeight(static_cast<DWRITE_FONT_WEIGHT>(std::clamp(part.fontWeight,1u,999u)),range);
                if(text.find(L'\t')!=text.npos)setTabStop(*measure.Get(),part);
                DWRITE_TEXT_METRICS metrics{};
                measure->GetMetrics(&metrics);
                result.width=metrics.widthIncludingTrailingWhitespace;
                result.height=metrics.height;
                if(part.flags&SelectOption)return result;
                measure->DetermineMinWidth(&result.minWidth);
                if(part.whiteSpace==WhiteSpaceMode::NoWrap||part.whiteSpace==WhiteSpaceMode::Pre)
                    result.minWidth=result.width;
                else if(part.wordBreak!=WordBreak::Normal||part.overflowWrap==OverflowWrap::Anywhere){
                    UINT32 count=0;
                    measure->GetClusterMetrics(nullptr,0,&count);
                    if(count&&count<=text.size()){
                        std::vector<DWRITE_CLUSTER_METRICS> clusters(count);
                        if(SUCCEEDED(measure->GetClusterMetrics(clusters.data(),count,&count))){
                            result.minWidth=0;
                            for(const auto& cluster:clusters)
                                if(!cluster.isWhitespace)result.minWidth=std::max(result.minWidth,cluster.width);
                        }
                    }
                }
            }
        }
        return result;
    };
    auto measureText=[&](size_t index){
        auto& cached=intrinsicRuns[index];
        if(!cached)cached=measureRun(index);
        return *cached;
    };
    // Size the control independently of its live selection. Option records
    // are not painted, but their labels use the same font as the field.
    std::unordered_map<size_t,float> selectWidths;
    auto optionWidth=[&](size_t index){
        const auto& field=doc.items[index];
        if(field.kind!=Kind::Open||field.control!=Control::Select||
           field.width.unit!=SizeUnit::Auto||field.width.intrinsic!=IntrinsicSize::None)return -1.f;
        auto [it,inserted]=selectWidths.try_emplace(index,0.f);
        if(inserted){
            float widest=0;
            for(auto i:selectOptionIndices(doc,index))
                widest=std::max(widest,measureRun(i).width);
            it->second=std::min(8192.f,std::ceil(widest)+20.f);
        }
        return it->second;
    };
    auto indexBlocks=[&]{
        if(blockEnds.empty()){
            blockEnds.resize(doc.items.size(),doc.items.size());
            intrinsicRuns.resize(doc.items.size());
            std::vector<size_t> nesting;
            for(size_t i=0;i<doc.items.size();++i){
                if(doc.items[i].kind==Kind::Open)nesting.push_back(i);
                else if(doc.items[i].kind==Kind::Close&&!nesting.empty()){
                    blockEnds[nesting.back()]=i;
                    nesting.pop_back();
                }
            }
        }
    };
    struct IntrinsicMeasurement {float available,minimum,maximum;};
    std::unordered_map<size_t,IntrinsicMeasurement> measurements;
    auto measureIntrinsic=[&](size_t open,float available){
        if(auto cached=measurements.find(open);cached!=measurements.end()&&cached->second.available==available)
            return cached->second;
        indexBlocks();
        float maximum=0,minimum=0,segment=0;
        const size_t end=blockEnds[open];
        for(size_t i=open+1;i<end&&intrinsicBudget;++i,--intrinsicBudget){
            const auto& part=doc.items[i];
            if(part.kind==Kind::Open&&part.position.outOfFlow()){
                i=std::min(end,blockEnds[i]);
                continue;
            }
            if(part.kind==Kind::Text&&!(part.flags&SelectOption)){
                const auto text=measureText(i);
                segment+=text.width;minimum=std::max(minimum,text.minWidth);
            }else if(part.kind==Kind::Image){
                Frame area{0,available,0,nullptr};
                const auto image=measureBox(doc,part,area,width,viewportHeight,true);
                segment+=image.width+image.horizontalEdges+image.margin[1]+image.margin[3];
                minimum=std::max(minimum,segment);
            }else if(part.kind==Kind::Open){
                float specified=resolve(part.width,available,width,viewportHeight,optionWidth(i));
                maximum=std::max({maximum,segment,specified});segment=0;
            }else if(part.kind==Kind::Break||part.kind==Kind::Close){
                maximum=std::max(maximum,segment);segment=0;
            }
        }
        IntrinsicMeasurement result{available,minimum,std::max({minimum,maximum,segment})};
        measurements.insert_or_assign(open,result);
        return result;
    };
    auto shrinkWidth=[&](size_t open,float available){
        const auto size=measureIntrinsic(open,available);
        return std::clamp(std::max(0.f,available),size.minimum,size.maximum);
    };
    auto sizeAutoTable=[&](Frame& frame,size_t index,const BoxDimensions& dimensions,bool shrink){
        const unsigned tracks=frame.columns;
        const auto gutter=frame.columnSpacing*(tracks+1);
        const float availableTracks=std::max(0.f,frame.width-gutter);
        std::vector<float> minimum(tracks),preferred(tracks);
        if(auto hints=tableTracks.columnHints.find(index);hints!=tableTracks.columnHints.end()){
            unsigned column=0;
            for(auto columnIndex:hints->second){
                const auto& hint=doc.items[columnIndex];
                const float desired=resolve(hint.width,availableTracks,width,viewportHeight,0.f);
                std::fill_n(preferred.begin()+column,hint.columnSpan,desired);
                if(hint.width.unit!=SizeUnit::Percent&&hint.width.percent==0)
                    std::fill_n(minimum.begin()+column,hint.columnSpan,desired);
                column+=hint.columnSpan;
            }
        }
        if(auto entries=tableTracks.tableCells.find(index);entries!=tableTracks.tableCells.end()){
            auto& cells=entries->second;
            std::stable_sort(cells.begin(),cells.end(),[&](size_t a,size_t b){
                return doc.items[a].columnSpan<doc.items[b].columnSpan;
            });
            for(auto cellIndex:cells){
                const auto& cell=doc.items[cellIndex];
                const auto span=cell.columnSpan;
                const auto first=tableTracks.cells[cellIndex].column;
                const auto metrics=measureIntrinsic(cellIndex,availableTracks);
                const auto dimensions=measureBox(doc,cell,frame,width,viewportHeight,false);
                const float cellEdges=dimensions.horizontalEdges-frame.columnSpacing*(span-1);
                const float widthHint=resolve(cell.width,availableTracks,width,viewportHeight,-1.f);
                const float hint=widthHint<0?0.f:widthHint+(cell.flags&BorderBox?0.f:dimensions.horizontalEdges);
                const bool absolute=cell.width.unit!=SizeUnit::Percent&&cell.width.percent==0;
                const float minimumWidth=std::max(std::max(metrics.minimum,dimensions.minWidth)+cellEdges,
                    absolute?hint-frame.columnSpacing*(span-1):0.f);
                const float preferredWidth=std::max(std::min(metrics.maximum,dimensions.maxWidth)+cellEdges,
                    hint-frame.columnSpacing*(span-1));
                const float minTotal=std::accumulate(minimum.begin()+first,minimum.begin()+first+span,0.f);
                const float minExtra=std::max(0.f,minimumWidth-minTotal)/span;
                for(unsigned column=first;column<first+span;++column){
                    minimum[column]+=minExtra;
                    preferred[column]=std::max(preferred[column],minimum[column]);
                }
                const float preferredTotal=std::accumulate(preferred.begin()+first,preferred.begin()+first+span,0.f);
                const float extra=std::max(0.f,preferredWidth-preferredTotal)/span;
                for(unsigned column=first;column<first+span;++column)preferred[column]+=extra;
            }
        }
        const float minTotal=std::accumulate(minimum.begin(),minimum.end(),0.f);
        const float preferredTotal=std::accumulate(preferred.begin(),preferred.end(),0.f);
        const float wanted=shrink?std::clamp(std::min(availableTracks,preferredTotal),
            std::max(0.f,dimensions.minWidth-gutter),std::max(0.f,dimensions.maxWidth-gutter)):availableTracks;
        const float usable=std::max(minTotal,wanted);
        const float progress=preferredTotal>minTotal?
            std::clamp((usable-minTotal)/(preferredTotal-minTotal),0.f,1.f):0.f;
        const float extra=std::max(0.f,usable-preferredTotal)/tracks;
        auto& edges=tableColumnEdges[index];
        edges.resize(tracks+1);
        for(unsigned column=0;column<tracks;++column)
            edges[column+1]=edges[column]+std::lerp(minimum[column],preferred[column],progress)+extra;
        frame.columnEdges=&edges;
        return usable+gutter;
    };
    auto makeFlex=[&](Frame& frame,size_t open,bool intrinsicCross=false){
        indexBlocks();
        auto plan=std::make_unique<FlexLayout>();
        const auto& container=*frame.style;
        const auto& flex=container.flex;
        plan->column=flex.direction==FlexDirection::Column||flex.direction==FlexDirection::ColumnReverse;
        const bool reversed=flex.direction==FlexDirection::ColumnReverse||flex.direction==FlexDirection::RowReverse;
        const bool rtl=container.flags&Rtl;
        plan->reverseMain=reversed!=(!plan->column&&rtl);
        plan->reverseCross=(flex.wrap==FlexWrap::WrapReverse)!=(plan->column&&rtl);
        plan->wrap=flex.wrap!=FlexWrap::NoWrap;
        plan->justify=flex.justify;
        plan->alignContent=flex.content;
        plan->mainSize=plan->column?frame.contentHeight:frame.width;
        plan->crossSize=plan->column?frame.width:frame.contentHeight;
        if(!plan->column){plan->crossMin=frame.minHeight;plan->crossMax=frame.maxHeight;}
        plan->contentTop=y;
        plan->mainGap=plan->column?resolve(flex.rowGap,frame.contentHeight,width,viewportHeight,0):
            resolve(flex.colGap,frame.width,width,viewportHeight,0);
        plan->crossGap=plan->column?resolve(flex.colGap,frame.width,width,viewportHeight,0):
            resolve(flex.rowGap,frame.contentHeight,width,viewportHeight,0);
        const auto end=blockEnds[open];
        for(size_t begin=open+1;begin<end;){
            const auto& item=doc.items[begin];
            if(item.kind==Kind::Open&&item.position.outOfFlow()){
                begin=std::min(end,blockEnds[begin]+1);
                continue;
            }
            if(container.detailsElement&&!container.detailsOpen&&!(item.summaryElement&&
               item.parentDomNodeId==container.domNodeId)){
                begin=item.kind==Kind::Open?std::min(end,blockEnds[begin]+1):begin+1;
                continue;
            }
            const bool anonymous=item.kind!=Kind::Open;
            size_t next=begin+1;
            if(anonymous)while(next<end&&doc.items[next].kind!=Kind::Open&&doc.items[next].kind!=Kind::Close)++next;
            else next=std::min(end,blockEnds[begin]+1);
            FlexSlot slot;
            slot.first=begin;
            slot.end=next;
            slot.anonymous=anonymous;
            slot.align=!anonymous&&item.flex.self!=FlexAlign::Auto?item.flex.self:flex.items;
            // The width contribution is measured before text wraps at the assigned width.
            float preferred=0,minimum=0,current=0,blockHeight=0,inlineHeight=0;
            bool hasContent=false;
            for(size_t i=begin;i<next&&intrinsicBudget;++i,--intrinsicBudget){
                const auto& part=doc.items[i];
                const bool replaced=part.kind==Kind::Image||part.image.length||part.imageAlt.length;
                if(replaced){
                    const auto image=measureBox(doc,part,frame,width,viewportHeight,true);
                    current+=image.width+image.horizontalEdges;
                    minimum=std::max(minimum,image.width+image.horizontalEdges);
                    inlineHeight=std::max(inlineHeight,image.height+image.verticalEdges);
                    hasContent=true;
                }else if(part.kind==Kind::Text&&!(part.flags&SelectOption)){
                    const auto measured=measureText(i);
                    current+=measured.width;
                    minimum=std::max(minimum,measured.minWidth);
                    inlineHeight=std::max(inlineHeight,measured.height);
                    hasContent|=measured.visible;
                }
                if(part.kind==Kind::Close||part.kind==Kind::Break){
                    preferred=std::max(preferred,current);
                    blockHeight+=inlineHeight;
                    current=inlineHeight=0;
                    hasContent|=part.kind==Kind::Break;
                }
            }
            preferred=std::max(preferred,current);
            blockHeight+=inlineHeight;
            if(anonymous&&!hasContent&&intrinsicBudget){begin=next;continue;}
            const bool image=!anonymous&&(item.image.length||item.imageAlt.length);
            const auto dimensions=anonymous?BoxDimensions{}:measureBox(doc,item,frame,width,viewportHeight,image,optionWidth(begin));
            const auto& margin=dimensions.margin;
            auto axisMargin=[&](int before,int after,bool reverse){
                if(reverse)std::swap(before,after);
                auto automatic=[&](int side){return !anonymous&&
                    ((side==1&&(item.flags&AutoRight))||(side==3&&(item.flags&AutoLeft))||
                     item.margin[side].unit==SizeUnit::Auto);};
                return FlexMargin{margin[before],margin[after],automatic(before),automatic(after)};
            };
            slot.mainMargin=plan->column?axisMargin(0,2,plan->reverseMain):axisMargin(3,1,plan->reverseMain);
            slot.crossMargin=plan->column?axisMargin(3,1,plan->reverseCross):axisMargin(0,2,plan->reverseCross);
            slot.order=anonymous?0:item.flex.order;
            slot.grow=anonymous?0:item.flex.grow;
            slot.shrink=anonymous?1:item.flex.shrink;
            const float mainEdges=plan->column?dimensions.verticalEdges:dimensions.horizontalEdges;
            const float crossEdges=plan->column?dimensions.horizontalEdges:dimensions.verticalEdges;
            slot.minimum=mainEdges+(plan->column?dimensions.minHeight:dimensions.minWidth);
            slot.maximum=mainEdges+(plan->column?dimensions.maxHeight:dimensions.maxWidth);
            slot.minCross=crossEdges+(plan->column?dimensions.minWidth:dimensions.minHeight);
            slot.maxCross=crossEdges+(plan->column?dimensions.maxWidth:dimensions.maxHeight);
            const auto mainProperty=plan->column?item.height:item.width;
            const auto crossProperty=plan->column?item.width:item.height;
            const float specified=anonymous||item.flex.basisContent?-1:resolve(mainProperty,plan->mainSize,width,viewportHeight,-1);
            const float basis=anonymous?-1:resolve(item.flex.basis,plan->mainSize,width,viewportHeight,-1);
            const float contentEdges=!anonymous&&(item.flags&BorderBox)?0:mainEdges;
            if(!anonymous&&optionWidth(begin)>=0)preferred=minimum=dimensions.width;
            const float natural=plan->column?(image?dimensions.height:blockHeight):image?dimensions.width:preferred;
            slot.intrinsicMain=plan->column&&specified<0&&basis<0&&!image;
            slot.autoMinMain=plan->column&&!item.scrollContainerY()&&(anonymous||item.minHeight.unit==SizeUnit::Auto);
            slot.base=basis>=0?std::max(mainEdges,basis+contentEdges):specified>=0?
                std::max(mainEdges,specified+contentEdges):std::max(0.f,natural)+mainEdges;
            if(!plan->column&&item.overflowX<OverflowMode::Hidden&&(anonymous||item.minWidth.unit==SizeUnit::Auto)){
                float intrinsic=mainEdges+minimum;
                if(specified>=0)intrinsic=std::min(intrinsic,specified+contentEdges);
                slot.minimum=std::min(slot.maximum,std::max(slot.minimum,intrinsic));
            }
            slot.autoCross=anonymous||resolve(crossProperty,plan->crossSize,width,viewportHeight,-1)<0;
            if(plan->column){
                float cross=slot.autoCross&&!image?preferred+crossEdges:dimensions.width+crossEdges;
                if(!intrinsicCross&&!plan->wrap&&slot.autoCross&&slot.align==FlexAlign::Stretch&&
                   !slot.crossMargin.autoBefore&&!slot.crossMargin.autoAfter)
                    cross=frame.width-slot.crossMargin.before-slot.crossMargin.after;
                else if(slot.autoCross)cross=std::min(cross,frame.width);
                slot.cross=std::clamp(cross,slot.minCross,slot.maxCross);
            }
            plan->slots.push_back(slot);
            begin=next;
        }
        plan->resolveMain();
        hasCoupledLayout=true;
        frame.flex=std::move(plan);
    };
    auto makeGrid=[&](Frame& frame,size_t open,bool shrinkToFit=false){
        indexBlocks();
        const auto& item=*frame.style;
        auto grid=std::make_unique<GridLayout>();
        auto& columns=grid->columns;
        auto& rows=grid->rows;
        grid->vw=width;grid->vh=viewportHeight;
        grid->rtl=bool(item.flags&Rtl);
        grid->dense=item.grid.dense;grid->columnFlow=item.grid.columnFlow;
        grid->contentTop=y;
        columns.available=shrinkToFit?-1.f:frame.width;
        rows.available=frame.contentHeight;
        columns.gap=resolve(item.flex.colGap,frame.width,width,viewportHeight,0);
        rows.gap=resolve(item.flex.rowGap,frame.contentHeight,width,viewportHeight,0);
        columns.align=item.flex.justify==FlexAlign::Auto?FlexAlign::Stretch:item.flex.justify;
        rows.align=item.flex.content;
        auto tracks=[&](Span span,const GridAxis& axis){
            return markup::parseGridTracks(markup::utf8(doc.read(span)),item.size,
                {axis.available,axis.gap,width,viewportHeight}).value_or(markup::GridTracks{});
        };
        columns.explicitTracks=tracks(item.grid.columns,columns);
        rows.explicitTracks=tracks(item.grid.rows,rows);
        columns.implicitTracks=tracks(item.grid.autoColumns,columns);
        rows.implicitTracks=tracks(item.grid.autoRows,rows);
        const auto areas=markup::parseGridAreas(markup::utf8(doc.read(item.grid.areas))).value_or(markup::GridAreas{});
        columns.explicitCount=std::max(areas.columns,columns.explicitTracks.tracks.size());
        rows.explicitCount=std::max(areas.rows,rows.explicitTracks.tracks.size());
        for(const auto& area:areas.named){
            auto nameLines=[&](GridAxis& axis,size_t begin,size_t span){
                auto& names=axis.explicitTracks.names;
                if(names.size()<=begin+span)names.resize(begin+span+1);
                names[begin].push_back(area.name+"-start");
                names[begin+span].push_back(area.name+"-end");
            };
            nameLines(columns,area.column,area.columns);nameLines(rows,area.row,area.rows);
        }
        const size_t end=blockEnds[open];
        for(size_t first=open+1;first<end;){
            const auto& child=doc.items[first];
            if(child.kind==Kind::Open&&child.position.outOfFlow()){
                first=std::min(end,blockEnds[first]+1);
                continue;
            }
            if(item.detailsElement&&!item.detailsOpen&&!(child.summaryElement&&child.parentDomNodeId==item.domNodeId)){
                first=child.kind==Kind::Open?std::min(end,blockEnds[first]+1):first+1;
                continue;
            }
            GridSlot slot;
            slot.first=first;
            slot.anonymous=child.kind!=Kind::Open;
            size_t next=first+1;
            if(slot.anonymous){
                bool visible=false;
                while(next<end&&doc.items[next].kind!=Kind::Open&&doc.items[next].kind!=Kind::Close)++next;
                for(size_t i=first;i<next;++i){
                    const auto& part=doc.items[i];
                    if(part.kind==Kind::Text&&!(part.flags&SelectOption)){
                        auto intrinsic=measureText(i);
                        slot.preferredWidth+=intrinsic.width;
                        slot.minWidth=std::max(slot.minWidth,intrinsic.minWidth);
                        slot.preferredHeight=std::max(slot.preferredHeight,intrinsic.height);
                        visible|=intrinsic.visible;
                    }else if(part.kind==Kind::Break)visible=true;
                    else if(part.kind==Kind::Image){
                        const auto image=measureBox(doc,part,frame,width,viewportHeight,true);
                        slot.preferredWidth+=image.width+image.horizontalEdges;
                        slot.minWidth=std::max(slot.minWidth,image.width+image.horizontalEdges);
                        slot.preferredHeight=std::max(slot.preferredHeight,image.height+image.verticalEdges);
                        visible=true;
                    }
                }
                if(!visible){first=next;continue;}
            }else{
                next=std::min(end,blockEnds[first]+1);
                const bool replaced=child.image.length||child.imageAlt.length;
                const auto dimensions=measureBox(doc,child,frame,width,viewportHeight,replaced,optionWidth(first));
                slot.order=child.flex.order;
                slot.margin=dimensions.margin;
                slot.autoMargin={child.margin[0].unit==SizeUnit::Auto,bool(child.flags&AutoRight),
                    child.margin[2].unit==SizeUnit::Auto,bool(child.flags&AutoLeft)};
                slot.autoWidth=resolve(child.width,frame.width,width,viewportHeight,optionWidth(first))<0&&!replaced;
                slot.autoHeight=resolve(child.height,frame.contentHeight,width,viewportHeight,-1)<0;
                slot.minWidth=dimensions.minWidth+dimensions.horizontalEdges;
                slot.maxWidth=dimensions.maxWidth+dimensions.horizontalEdges;
                slot.minHeight=dimensions.minHeight+dimensions.verticalEdges;
                slot.maxHeight=dimensions.maxHeight+dimensions.verticalEdges;
                slot.preferredWidth=slot.autoWidth?
                    std::clamp(shrinkWidth(first,1e6f)+dimensions.horizontalEdges,slot.minWidth,slot.maxWidth):
                    dimensions.width+dimensions.horizontalEdges;
                slot.width=slot.preferredWidth;
                slot.preferredHeight=std::max(dimensions.minHeight,slot.autoWidth&&dimensions.heightFromRatio?-1.f:dimensions.height)+
                    dimensions.verticalEdges;
                slot.height=slot.preferredHeight;
                GridLayout::resolvePlacement(slot,child,doc,columns,rows,areas);
            }
            slot.end=next;
            slot.justify=!slot.anonymous&&child.grid.justifySelf!=FlexAlign::Auto?child.grid.justifySelf:item.grid.justifyItems;
            slot.align=!slot.anonymous&&child.flex.self!=FlexAlign::Auto?child.flex.self:item.flex.items;
            grid->slots.push_back(slot);
            first=next;
        }
        grid->place();
        grid->sizeColumns();
        grid->sizeRows();
        frame.grid=std::move(grid);
        hasCoupledLayout=true;
    };
    std::wstring text;
    std::vector<Run> spans;
    constexpr unsigned appearance=Bold|Italic|Underline|Placeholder;
    auto effectiveColor=[](const Document& owner,const Run& run){
        const auto& item=*run.item;
        if(!item.visible)return 0u;
        if(run.textMarker)return item.markerInk;
        if((item.control==Control::Text||item.control==Control::TextArea)&&item.controlId<owner.items.size()){
            const auto& field=owner.items[item.controlId];
            if(field.placeholder.length){
                auto edited=owner.formValues.find(field.domNodeId);
                if(edited!=owner.formValues.end()?edited->second.empty():
                   (item.flags&Placeholder)||(item.control==Control::TextArea&&!item.text.length))
                    return field.placeholderInk;
            }
        }
        return item.color;
    };
    ComPtr<IDWriteInlineObject> ellipsisSign;
    auto lineKey=[&](const Document& owner,std::wstring_view lineText,float lineWidth,unsigned flags,
                     bool ellipsis,const std::vector<Run>& runs){
        std::uint64_t hash=0xcbf29ce484222325ull;
        auto mix=[&](std::uint64_t value){hash^=value+0x9e3779b97f4a7c15ull+(hash<<6)+(hash>>2);};
        mix(std::hash<std::wstring_view>{}(lineText));mix(std::hash<float>{}(lineWidth));mix(flags);mix(ellipsis);mix(runs.size());
        for(const auto& run:runs){
            const auto& item=*run.item;
            mix(item.domNodeId);mix(unsigned(item.kind));mix(run.range.startPosition);mix(run.range.length);
            mix(item.size);mix(effectiveColor(owner,run));mix(item.flags&appearance);
            mix(item.strikeThrough);mix(item.overline);mix(item.customDecoration());mix(item.customUnderline());mix(item.textShadowCount!=0);
            mix(std::hash<float>{}(item.letterSpacing));
            mix(std::hash<float>{}(item.wordSpacing));
            mix(item.fontWeight);
            mix(item.fontStretch);
            mix(unsigned(item.fontStyle));
            mix(unsigned(item.textTransform));
            mix(std::hash<float>{}(item.tabSpaceCount));
            mix(unsigned(item.whiteSpace));mix(unsigned(item.wordBreak));mix(unsigned(item.overflowWrap));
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
       previous->layout->generation==generation&&previous->layout->fontRevision==fontRevision){
        const auto& oldLines=previous->layout->lines;
        previousLines.reserve(oldLines.size());
        previousLineUsed.resize(oldLines.size());
        for(size_t i=0;i<oldLines.size();++i){
            const auto& line=oldLines[i];
            if(std::any_of(line.runs.begin(),line.runs.end(),[](const Run& run){return run.object();}))continue;
            previousLines.emplace(lineKey(*previous,line.text,line.width,line.alignmentFlags,line.ellipsis,line.runs),i);
        }
    }
    auto flush=[&]{
        if(text.empty())return;
        auto& frame=stack.back();
        frame.previousMargin=0;
        FlexSlot* slot=nullptr;
        GridSlot* gridSlot=nullptr;
        if(frame.flex){
            const auto index=size_t(spans.front().item-doc.items.data());
            auto& candidates=frame.flex->slots;
            auto found=std::upper_bound(candidates.begin(),candidates.end(),index,
                [](size_t key,const FlexSlot& item){return key<item.first;});
            if(found==candidates.begin()||!(--found)->anonymous||index>=found->end){
                text.clear();spans.clear();return;
            }
            slot=&*found;
            slot->firstLine=lines.size();
            y=frame.flex->contentTop;
        }
        if(frame.grid){
            const auto item=size_t(spans.front().item-doc.items.data());
            auto& candidates=frame.grid->slots;
            auto found=std::upper_bound(candidates.begin(),candidates.end(),item,
                [](size_t index,const GridSlot& candidate){return index<candidate.first;});
            if(found==candidates.begin()||!(--found)->anonymous||item>=found->end){
                text.clear();spans.clear();return;
            }
            gridSlot=&*found;
            gridSlot->firstLine=lines.size();
            y=frame.grid->contentTop;
        }
        const float lineWidth=gridSlot?gridSlot->width:slot?
            (frame.flex->column?slot->cross:slot->main):frame.width;
        constexpr unsigned alignment=Rtl|AutoDirection|Center|Left|Right|AlignEnd|Justify;
        auto flags=(frame.style?frame.style->flags:spans.front().item->flags)&alignment;
        Line line{frame.x,y,0,lineWidth,flags,{},{},{},{}};
        line.owner=frame.style?frame.box:LayoutBlock::root;
        // Reuse any unchanged shaped line, even after earlier DOM nodes move it.
        bool hasImage=std::any_of(spans.begin(),spans.end(),[](const Run& run){return run.object();});
        line.ellipsis=!hasImage&&frame.style&&frame.style->textOverflowEllipsis&&frame.style->clipsX()&&
            std::all_of(spans.begin(),spans.end(),[](const Run& run){
                return run.item->whiteSpace==WhiteSpaceMode::NoWrap||run.item->whiteSpace==WhiteSpaceMode::Pre;
            });
        if(!previousLines.empty()&&!hasImage){
            auto key=lineKey(doc,text,lineWidth,flags,line.ellipsis,spans);
            auto [first,last]=previousLines.equal_range(key);
            for(auto candidate=first;candidate!=last;++candidate){
                auto oldIndex=candidate->second;
                if(previousLineUsed[oldIndex])continue;
                const auto& old=previous->layout->lines[oldIndex];
                bool same=old.text==text&&old.width==lineWidth&&old.alignmentFlags==flags&&
                    old.ellipsis==line.ellipsis&&old.runs.size()==spans.size();
                for(size_t i=0;same&&i<spans.size();++i){
                    const auto& oldRun=old.runs[i];
                    const auto& currentRun=spans[i];
                    const auto& a=*oldRun.item;
                    const auto& b=*currentRun.item;
                    same=oldRun.range.startPosition==currentRun.range.startPosition&&
                        oldRun.range.length==currentRun.range.length&&a.domNodeId==b.domNodeId&&
                        a.kind!=Kind::Image&&b.kind!=Kind::Image&&a.kind==b.kind&&a.size==b.size&&
                        effectiveColor(*previous,oldRun)==effectiveColor(doc,currentRun)&&
                        (a.flags&appearance)==(b.flags&appearance)&&
                        a.strikeThrough==b.strikeThrough&&
                        a.overline==b.overline&&a.customDecoration()==b.customDecoration()&&a.customUnderline()==b.customUnderline()&&
                        (a.textShadowCount!=0)==(b.textShadowCount!=0)&&
                        a.letterSpacing==b.letterSpacing&&
                        a.wordSpacing==b.wordSpacing&&
                        a.fontWeight==b.fontWeight&&
                        a.fontStretch==b.fontStretch&&
                        a.fontStyle==b.fontStyle&&
                        a.textTransform==b.textTransform&&
                        a.whiteSpace==b.whiteSpace&&a.tabSpaceCount==b.tabSpaceCount&&a.tabStopLength==b.tabStopLength&&a.wordBreak==b.wordBreak&&a.overflowWrap==b.overflowWrap&&
                        a.fontVariantCaps==b.fontVariantCaps&&
                        a.fontFeatureOn==b.fontFeatureOn&&a.fontFeatureOff==b.fontFeatureOff&&
                        a.lineHeightKind==b.lineHeightKind&&a.lineHeight==b.lineHeight&&
                        previous->read(a.font)==doc.read(b.font);
                }
                if(same){
                    line.layout=old.layout;
                    line.height=old.height;
                    line.lineBoxes=old.lineBoxes;
                    previousLineUsed[oldIndex]=1;
                    break;
                }
            }
        }
        if(!line.layout&&SUCCEEDED(graphics.write->CreateTextLayout(text.data(),UINT32(text.size()),format,
            std::max(1.f,lineWidth),1000000.f,&line.layout))){
            auto layout=line.layout.Get();
            ComPtr<IDWriteTextLayout1> spacing;
            if(std::any_of(spans.begin(),spans.end(),[](const Run& run){
                return run.item->letterSpacing!=0||run.item->wordSpacing!=0;
            }))line.layout.As(&spacing);
            auto wrapping=DWRITE_WORD_WRAPPING_NO_WRAP;
            // DirectWrite chooses one wrapping mode for the entire paragraph.
            for(const auto& run:spans){
                const auto& item=*run.item;
                if(item.whiteSpace==WhiteSpaceMode::NoWrap||item.whiteSpace==WhiteSpaceMode::Pre)continue;
                if(item.wordBreak==WordBreak::BreakAll){
                    wrapping=DWRITE_WORD_WRAPPING_CHARACTER;
                    break;
                }
                if(item.wordBreak==WordBreak::BreakWord||item.overflowWrap!=OverflowWrap::Normal)
                    wrapping=DWRITE_WORD_WRAPPING_EMERGENCY_BREAK;
                else if(wrapping==DWRITE_WORD_WRAPPING_NO_WRAP)
                    wrapping=DWRITE_WORD_WRAPPING_WHOLE_WORD;
            }
            layout->SetWordWrapping(wrapping);
            if(const auto tab=text.find(L'\t');tab!=text.npos){
                auto run=std::lower_bound(spans.begin(),spans.end(),tab,[](const Run& candidate,size_t at){
                    return size_t(candidate.range.startPosition)+candidate.range.length<=at;
                });
                if(run!=spans.end())setTabStop(*layout,*run->item);
            }
            if(line.ellipsis){
                if(!ellipsisSign)graphics.write->CreateEllipsisTrimmingSign(format,ellipsisSign.GetAddressOf());
                if(ellipsisSign){
                    const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
                    layout->SetTrimming(&trimming,ellipsisSign.Get());
                }
            }
            bool rtl=flags&Rtl;
            if(flags&AutoDirection)rtl=firstStrongRtl(text,rtl);
            layout->SetReadingDirection(rtl?DWRITE_READING_DIRECTION_RIGHT_TO_LEFT:DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
            if(flags&Center)layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            else if(flags&Justify)layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_JUSTIFIED);
            else if((flags&AlignEnd)||(rtl&&(flags&Left))||(!rtl&&(flags&Right)))layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            for(auto& run:spans){
                auto& style=*run.item;
                auto range=run.range;
                if(run.object()){
                    if(run.edgeAligned())setInlineMetrics(*layout,run,0,0);
                    else setInlineMetrics(*layout,run,run.objectHeight,run.baseline);
                    continue;
                }
                applyDocumentFont(*layout,doc,style,std::wstring_view(text).substr(range.startPosition,range.length),range);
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
                if((style.flags&Underline)&&!style.customUnderline())layout->SetUnderline(TRUE,range);
                if(style.strikeThrough&&!style.customDecoration())layout->SetStrikethrough(TRUE,range);
                if(auto b=brush(effectiveColor(doc,run))){
                    ComPtr<ID2D1SolidColorBrush> distinct;
                    // Keep DirectWrite glyph callbacks within each shadowed style range.
                    if(style.visible&&style.textShadowCount&&
                       SUCCEEDED(graphics.target->CreateSolidColorBrush(b->GetColor(),distinct.GetAddressOf())))
                        b=distinct.Get();
                    layout->SetDrawingEffect(b,range);
                }
            }
            float requestedLineHeight=0.f;
            float imageAscent=0.f,imageDescent=0.f;
            bool explicitLineHeight=false,hasNormalLineHeight=false,edgeAligned=false;
            for(const auto& run:spans){
                const auto& style=*run.item;
                if(run.object()){
                    if(run.edgeAligned()){edgeAligned=true;continue;}
                    imageAscent=std::max(imageAscent,run.baseline);
                    imageDescent=std::max(imageDescent,run.objectHeight-run.baseline);
                    continue;
                }
                if(style.lineHeightKind==LineHeightKind::Normal){hasNormalLineHeight=true;continue;}
                const float requested=style.lineHeightKind==LineHeightKind::Number?
                    style.lineHeight*float(style.size):style.lineHeight;
                requestedLineHeight=std::max(requestedLineHeight,std::min(requested,8192.f));
                explicitLineHeight=true;
            }
            if(edgeAligned){
                // Even a row consisting only of images has a parent font strut.
                if(frame.style){
                    const auto& parent=*frame.style;
                    const float height=parent.lineHeightKind==LineHeightKind::Number?
                        parent.lineHeight*parent.size:parent.lineHeightKind==LineHeightKind::Normal?
                        parent.size*1.2f:parent.lineHeight;
                    requestedLineHeight=std::max(requestedLineHeight,std::min(height,8192.f));
                }
                alignRowEdges(*layout,spans,requestedLineHeight);
            }else if(explicitLineHeight){
                UINT32 metricCount=0;
                layout->GetLineMetrics(nullptr,0,&metricCount);
                // Uniform spacing would stretch every text row to the height
                // of a single tall image. Keep DirectWrite's per-row metrics.
                if(metricCount&&!(metricCount>1&&imageAscent+imageDescent>requestedLineHeight)){
                    std::vector<DWRITE_LINE_METRICS> lineMetrics(metricCount);
                    if(SUCCEEDED(layout->GetLineMetrics(lineMetrics.data(),metricCount,&metricCount))&&!lineMetrics.empty()){
                        const float naturalHeight=lineMetrics.front().height;
                        float tallest=naturalHeight;
                        if(hasNormalLineHeight)for(const auto& row:lineMetrics)tallest=std::max(tallest,row.height);
                        const float targetHeight=std::max(imageAscent+imageDescent,hasNormalLineHeight?
                            std::max(tallest,requestedLineHeight):requestedLineHeight);
                        if(targetHeight>0){
                            const float baseline=std::clamp(lineMetrics.front().baseline+
                                (targetHeight-naturalHeight)*.5f,imageAscent,std::max(imageAscent,targetHeight-imageDescent));
                            layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,targetHeight,baseline);
                        }
                    }
                }
            }
            DWRITE_TEXT_METRICS metrics{};
            layout->GetMetrics(&metrics);
            line.height=metrics.height;
            UINT32 count=0;
            layout->GetLineMetrics(nullptr,0,&count);
            std::vector<DWRITE_LINE_METRICS> visual(count);
            if(count&&SUCCEEDED(layout->GetLineMetrics(visual.data(),count,&count))){
                UINT32 start=0;
                float top=0;
                for(UINT32 i=0;i<count;++i){
                    const auto& row=visual[i];
                    line.lineBoxes.push_back({{start,row.length},top,row.height,row.baseline});
                    start+=row.length;
                    top+=row.height;
                }
            }
        }
        if(line.layout){
            y+=line.height;
            extent=std::max(extent,y);
            frame.bottom=std::max(frame.bottom,y);
            if(!lines.empty()&&lines.back().y+lines.back().height>line.y)orderedLines=false;
            line.runs=std::move(spans);
            line.text=std::move(text);
            if(slot){
                slot->measured=true;
                if(frame.flex->column){
                    slot->base=line.height;
                    if(slot->autoMinMain)slot->minimum=line.height;
                }
                else slot->cross=line.height;
                slot->baseline=line.lineBoxes.empty()?line.height:line.lineBoxes.front().baseline;
                slot->endLine=lines.size()+1;
            }
            if(gridSlot){
                gridSlot->measured=true;
                gridSlot->preferredHeight=gridSlot->height=line.height;
                gridSlot->baseline=line.lineBoxes.empty()?line.height:line.lineBoxes.front().baseline;
                gridSlot->endLine=lines.size()+1;
            }
            for(const auto& run:line.runs)if(run.inlineEndBox){
                if(auto bounds=line.objectBounds(run)){
                    const auto& box=boxes[run.inlineBox];
                    const float dx=bounds->left+run.margin[3]-box.x;
                    const float dy=bounds->top+run.margin[0]-box.y;
                    for(size_t i=run.inlineBox;i<run.inlineEndBox;++i){boxes[i].x+=dx;boxes[i].y+=dy;}
                    for(size_t i=run.inlineFirstLine;i<run.inlineEndLine;++i){lines[i].x+=dx;lines[i].y+=dy;}
                }
            }
            lines.push_back(std::move(line));
        }
        text.clear();spans.clear();
    };
    size_t used=0;
    auto extendOrder=[](std::vector<size_t>& order,size_t size){
        const auto old=order.size();
        order.resize(size);
        std::iota(order.begin()+old,order.end(),old);
    };
    auto orderFragments=[&](const auto& plan){
        using Slot=typename std::decay_t<decltype(plan.slots)>::value_type;
        std::vector<const Slot*> ordered;
        for(const auto& slot:plan.slots)if(slot.measured)ordered.push_back(&slot);
        auto before=[](const Slot* a,const Slot* b){return a->order<b->order;};
        if(std::is_sorted(ordered.begin(),ordered.end(),before))return;
        std::stable_sort(ordered.begin(),ordered.end(),before);
        auto reorder=[&](std::vector<size_t>& order,size_t size,bool boxFragments){
            size_t first=size,last=0;
            std::vector<std::pair<size_t,size_t>> ranges;
            size_t total=0;
            for(auto slot:ordered){
                if(boxFragments&&slot->anonymous)continue;
                const auto begin=boxFragments?slot->box:slot->anonymous?slot->firstLine:blocks[slot->box].firstLine;
                const auto end=boxFragments?blocks[slot->box].endBox:slot->anonymous?slot->endLine:blocks[slot->box].endLine;
                if(begin==end)continue;
                ranges.emplace_back(begin,end);
                first=std::min(first,begin);last=std::max(last,end);
                total+=end-begin;
            }
            if(!total||total!=last-first)return;
            extendOrder(order,size);
            std::vector<size_t> values;
            values.reserve(total);
            for(auto [begin,end]:ranges)values.insert(values.end(),order.begin()+begin,order.begin()+end);
            std::copy(values.begin(),values.end(),order.begin()+first);
        };
        reorder(boxPaintOrder,boxes.size(),true);
        reorder(linePaintOrder,lines.size(),false);
    };
    auto finishFlex=[&](Frame& frame){
        auto& plan=*frame.flex;
        if(plan.column){
            for(auto& slot:plan.slots)if(!slot.measured)slot.base=slot.minimum=slot.maximum=0;
            plan.resolveMain();
            if(plan.mainSize<0){
                float natural=0;
                for(const auto& line:plan.lines)natural=std::max(natural,line.mainUsed);
                const float clamped=std::clamp(natural,frame.minHeight,frame.maxHeight);
                if(clamped!=natural){plan.mainSize=clamped;plan.resolveMain();}
            }
        }
        plan.resolveCross();
        orderFragments(plan);
        float mainHeight=0;
        for(auto& slot:plan.slots){
            if(!slot.measured)continue;
            const float x=frame.x+(plan.column?slot.crossPosition:slot.mainPosition);
            const float top=plan.contentTop+(plan.column?slot.mainPosition:slot.crossPosition);
            if(slot.anonymous){
                if(slot.firstLine>=slot.endLine)continue;
                const float dx=x-lines[slot.firstLine].x,dy=top-lines[slot.firstLine].y;
                for(size_t i=slot.firstLine;i<slot.endLine;++i){lines[i].x+=dx;lines[i].y+=dy;}
            }else{
                auto& root=boxes[slot.box];
                const auto& block=blocks[slot.box];
                const float dx=x-root.x,dy=top-root.y;
                for(size_t i=slot.box;i<block.endBox;++i){boxes[i].x+=dx;boxes[i].y+=dy;}
                for(size_t i=block.firstLine;i<block.endLine;++i){lines[i].x+=dx;lines[i].y+=dy;}
                root.width=plan.column?slot.cross:slot.main;
                root.height=plan.column?slot.main:slot.cross;
            }
            mainHeight=std::max(mainHeight,slot.mainPosition+slot.main+slot.mainMargin.after);
        }
        if(plan.column&&plan.mainSize<0){
            mainHeight=0;
            for(const auto& line:plan.lines)mainHeight=std::max(mainHeight,line.mainUsed);
        }
        return plan.column?(plan.mainSize>=0?plan.mainSize:mainHeight):plan.crossSize;
    };
    auto finishGrid=[&](Frame& frame){
        auto& grid=*frame.grid;
        grid.sizeRows();
        if(grid.rows.available<0){
            const float natural=grid.rows.extent;
            const float clamped=std::clamp(natural,frame.minHeight,frame.maxHeight);
            if(clamped!=natural){grid.rows.available=clamped;grid.sizeRows();}
        }
        orderFragments(grid);
        for(const auto& slot:grid.slots){
            if(!slot.measured)continue;
            const float left=frame.x+grid.x(slot),top=grid.contentTop+grid.y(slot);
            if(slot.anonymous){
                if(slot.firstLine>=slot.endLine)continue;
                float dx=left-lines[slot.firstLine].x,dy=top-lines[slot.firstLine].y;
                for(size_t i=slot.firstLine;i<slot.endLine;++i){lines[i].x+=dx;lines[i].y+=dy;}
            }else{
                auto& box=boxes[slot.box];
                const auto& block=blocks[slot.box];
                float dx=left-box.x,dy=top-box.y;
                for(size_t i=slot.box;i<block.endBox;++i){boxes[i].x+=dx;boxes[i].y+=dy;}
                for(size_t i=block.firstLine;i<block.endLine;++i){lines[i].x+=dx;lines[i].y+=dy;}
                box.width=slot.width;box.height=slot.height;
            }
        }
        return grid.rows.extent;
    };
    auto normalBlock=[](const Item& item){
        return canCollapseSibling(item)&&!item.inlineBlock&&!item.position.inlineBox&&
            !item.flex.container&&!item.grid.container&&!item.clipsOverflow()&&!item.border&&
            !item.detailsElement&&!item.summaryElement;
    };
    auto close=[&](size_t endItem){
        if(stack.size()==1)return;
        auto frame=std::move(stack.back());stack.pop_back();
        auto& s=*frame.style;
        if(s.position.mode!=PositionMode::Static)--positionDepth;
        if(s.wheelScrollY())--scrollDepth;
        auto& box=boxes[frame.box];
        float content=frame.contentHeight;
        if(frame.flex){
            content=finishFlex(frame);
            --flexDepth;
        }
        if(frame.grid){
            content=finishGrid(frame);
            --gridDepth;
        }
        if(s.flags&TableRow){
            y=frame.rowBottom;
            auto ending=spanningCellsEndingAt.find(blocks[frame.box].firstItem);
            if(ending!=spanningCellsEndingAt.end()){
                for(auto index:ending->second)y=std::max(y,boxes[index].y+boxes[index].height);
            }
            content=std::max({content,y-frame.rowTop,frame.minHeight});
            const float bottom=frame.rowTop+content;
            for(auto index:frame.cells)boxes[index].height=std::max(boxes[index].height,bottom-boxes[index].y);
            if(ending!=spanningCellsEndingAt.end()){
                for(auto index:ending->second)boxes[index].height=std::max(boxes[index].height,bottom-boxes[index].y);
                spanningCellsEndingAt.erase(ending);
            }
        }
        if(frame.shareBottom&&frame.previousMargin!=0){
            y-=frame.previousMargin;
            frame.bottomMargin=collapseMargins(frame.bottomMargin,frame.previousMargin);
        }
        const float flowedHeight=y-box.y-box.padding[0]-s.border;
        if((s.flags&Table)&&frame.columns&&frame.rowSpacing>0)
            content=std::max(content,std::clamp(flowedHeight+frame.rowSpacing,frame.minHeight,frame.maxHeight));
        if(content<0)content=std::clamp(flowedHeight,frame.minHeight,frame.maxHeight);
        box.height=content+frame.verticalEdges;
        if((s.flags&TableCell)&&s.hideEmptyCells&&!frame.collapsedTable&&!frame.visibleContent)
            box.hideEmptyCell=true;
        extent=std::max(extent,box.y+box.height);
        y=box.y+box.height+frame.bottomMargin;
        auto& block=blocks[frame.box];
        block.endItem=endItem;
        block.endBox=boxes.size();
        block.endLine=lines.size();
        block.characters=used-frame.firstCharacter;
        block.exitY=y;
        block.bottom=std::max(frame.bottom,box.y+box.height);
        block.reusable=block.reusable&&endItem!=0;
        auto& parent=stack.back();
        if(parent.flex)if(auto* slot=parent.flex->find(block.firstItem)){
            slot->measured=true;
            slot->box=frame.box;
            if(parent.flex->column){
                if(slot->intrinsicMain)slot->base=box.height;
                if(slot->autoMinMain){
                    float flowing=std::max(0.f,frame.bottom-box.y+box.padding[2]+s.border);
                    if(!std::isfinite(flowing))flowing=0;
                    const float specified=resolve(s.height,parent.contentHeight,width,viewportHeight,-1);
                    if(specified>=0)flowing=std::min(flowing,specified+(s.flags&BorderBox?0:frame.verticalEdges));
                    slot->minimum=std::min(slot->maximum,std::max(slot->minimum,flowing));
                }
                slot->cross=box.width;
            }else slot->cross=box.height;
            slot->baseline=block.firstLine<block.endLine&&!lines[block.firstLine].lineBoxes.empty()?
                lines[block.firstLine].y-box.y+lines[block.firstLine].lineBoxes.front().baseline:box.height;
        }
        if(parent.grid)if(auto* slot=parent.grid->find(block.firstItem)){
            slot->measured=true;
            slot->box=frame.box;
            slot->height=slot->preferredHeight=box.height;
            slot->width=box.width;
            slot->baseline=block.firstLine<block.endLine&&!lines[block.firstLine].lineBoxes.empty()?
                lines[block.firstLine].y-box.y+lines[block.firstLine].lineBoxes.front().baseline:box.height;
        }
        if(!s.position.outOfFlow()){
            if(parent.trackCellContent){
                parent.visibleContent|=frame.visibleContent||(s.visible&&
                    (s.control!=Control::None||s.image.length||s.imageAlt.length||s.background||s.backgroundImage.length||
                     s.backgroundKind!=BackgroundKind::Solid||s.border>0));
            }
            parent.previousMargin=canCollapseSibling(s)?frame.bottomMargin:0.f;
            parent.bottom=std::max(parent.bottom,block.bottom);
            if((s.flags&TableCell)&&parent.style&&(parent.style->flags&TableRow)&&
               (tableTracks.cells.empty()||!parent.columns||
                tableTracks.cells[block.firstItem].lastRow==blocks[parent.box].firstItem))
                parent.rowBottom=std::max(parent.rowBottom,y);
        }
        block.outgoingMargin=parent.previousMargin;
        if(parent.style&&!block.reusable)blocks[parent.box].reusable=false;
        if(frame.inlineFlow){
            auto& flow=*frame.inlineFlow;
            text=std::move(flow.text);
            spans=std::move(flow.runs);
            y=flow.y;
            if(flow.detached)return;
            parent.previousMargin=0;
            Run run{{UINT32(text.size()),1},&s};
            run.margin=flow.margin;
            run.objectWidth=std::max(0.f,box.width+flow.margin[1]+flow.margin[3]);
            run.objectHeight=std::max(0.f,box.height+flow.margin[0]+flow.margin[2]);
            float baseline=box.height+flow.margin[2];
            if(box.style->control!=Control::TextArea&&block.firstLine<block.endLine&&
               !lines[block.firstLine].lineBoxes.empty())
                baseline=lines[block.firstLine].y-box.y+lines[block.firstLine].lineBoxes.front().baseline;
            if(s.inlineAlign==InlineAlign::Sub)baseline-=s.size*.2f;
            else if(s.inlineAlign==InlineAlign::Super)baseline+=s.size*.33f;
            run.baseline=flow.margin[0]+baseline;
            run.inlineBox=frame.box;
            run.inlineEndBox=block.endBox;
            run.inlineFirstLine=block.firstLine;
            run.inlineEndLine=block.endLine;
            spans.push_back(run);
            text.push_back(L'\ufffc');
            ++used;
        }
    };
    DisclosureVisibility disclosure;
    std::unordered_multimap<DomNodeId,size_t> oldBlocks;
    const Layout* oldLayout=local?local:previous?previous->layout.get():nullptr;
    if(oldLayout&&oldLayout->width==width&&oldLayout->viewportHeight==viewportHeight&&
       oldLayout->scale==scale&&oldLayout->generation==generation&&oldLayout->fontRevision==fontRevision){
        for(size_t i=0;i<oldLayout->blocks.size();++i){
            const auto& block=oldLayout->blocks[i];
            if(block.reusable)oldBlocks.emplace(oldLayout->boxes[i].style->domNodeId,i);
        }
    }
    // Bound failed comparisons on deeply nested or substantially changed pages.
    size_t comparisons=doc.items.size()*8;
    auto reuse=[&](size_t index,bool sharedTop)->size_t{
        if(oldBlocks.empty()||flexDepth||gridDepth||positionDepth||scrollDepth||stack.size()<=2||!disclosure.stack.empty())return 0;
        auto& parent=stack.back();
        if(parent.trackCellContent||parent.columns||(parent.style&&(parent.style->flags&TableRow)))return 0;
        const auto [first,last]=oldBlocks.equal_range(doc.items[index].domNodeId);
        for(auto candidate=first;candidate!=last;++candidate){
            const size_t oldIndex=candidate->second;
            const auto& block=oldLayout->blocks[oldIndex];
            const size_t count=block.endItem-block.firstItem;
            if(block.sharedTop!=sharedTop||count>comparisons||count>doc.items.size()-index||block.characters>charLimit-std::min<size_t>(used,charLimit)||
               block.parentX!=parent.x||block.parentWidth!=parent.width||block.parentHeight!=parent.contentHeight||block.incomingMargin!=parent.previousMargin)
                continue;
            if(!matchesSubtree(*previous,doc,block,index,comparisons))continue;
            const float delta=y-block.entryY;
            appendSubtree(*previous,doc,*oldLayout,oldIndex,index,parent.box,delta);
            y=block.exitY+delta;
            parent.previousMargin=block.outgoingMargin;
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
        if(!disclosure.visit(s)||s.kind==Kind::TableColumn)continue;
        const bool imageElement=s.image.length||s.imageAlt.length;
        if(s.kind==Kind::Image){
            if(used>=charLimit)break;
            auto& frame=stack.back();
            const auto box=measureBox(doc,s,frame,width,viewportHeight,true);
            const float outerWidth=std::max(0.f,box.width+box.horizontalEdges+box.margin[3]+box.margin[1]);
            // A full-width image forces a soft break on either side. Shape
            // adjacent prose independently so it keeps the paragraph line-height.
            const bool ownRow=!frame.flex&&!frame.grid&&frame.width>0&&outerWidth>=frame.width&&
                s.whiteSpace==WhiteSpaceMode::Normal&&(!frame.style||frame.style->whiteSpace==WhiteSpaceMode::Normal);
            if(ownRow&&!text.empty()&&text.back()!=L'\n')flush();
            Run run{{UINT32(text.size()),1},&s};
            run.margin=box.margin;
            run.objectWidth=outerWidth;
            run.objectHeight=std::max(0.f,box.height+box.verticalEdges+box.margin[0]+box.margin[2]);
            run.baseline=run.objectHeight;
            switch(s.inlineAlign){
            case InlineAlign::Top:
            case InlineAlign::Bottom:
            case InlineAlign::Baseline:break;
            case InlineAlign::Middle:run.baseline=run.objectHeight*.5f+s.size*.25f;break;
            case InlineAlign::Sub:run.baseline-=s.size*.2f;break;
            case InlineAlign::Super:run.baseline+=s.size*.33f;break;
            case InlineAlign::Offset:{
                const float lineHeight=s.lineHeightKind==LineHeightKind::Normal?s.size*1.2f:
                    s.lineHeightKind==LineHeightKind::Number?s.lineHeight*s.size:s.lineHeight;
                run.baseline+=resolve(s.inlineOffset,lineHeight,width,viewportHeight,0.f,-8192.f);
                break;
            }
            }
            run.imageLeft=box.margin[3]+s.border+box.padding[3];
            run.imageTop=box.margin[0]+s.border+box.padding[0];
            run.imageWidth=box.width;
            run.imageHeight=box.height;
            if(frame.trackCellContent&&s.visible)frame.visibleContent=true;
            spans.push_back(run);
            text.push_back(L'\ufffc');
            ++used;
            if(ownRow&&index+1<doc.items.size()&&doc.items[index+1].kind==Kind::Text&&
               doc.items[index+1].whiteSpace==WhiteSpaceMode::Normal)flush();
            continue;
        }
        if(s.kind==Kind::Text||s.kind==Kind::Break){
            if(s.flags&SelectOption)continue;
            if(s.control==Control::TextArea&&s.controlId<doc.items.size()){
                const auto& field=doc.items[s.controlId];
                auto current=doc.formValues.find(field.domNodeId);
                if(current!=doc.formValues.end()||(!s.text.length&&s.kind==Kind::Text&&field.placeholder.length)){
                    if(!replacedTextareas.insert(s.controlId).second)continue;
                    auto shown=current==doc.formValues.end()||current->second.empty()?
                        doc.read(field.placeholder):std::wstring_view(current->second);
                    if(shown.empty())continue;
                    spans.push_back({{UINT32(text.size()),UINT32(shown.size())},&s});
                    text+=shown;
                    used+=shown.size();
                    if(used>charLimit)break;
                    continue;
                }
            }
            // Bound expansion even if a compromised child repeats a span.
            auto rendered=s.kind==Kind::Break?std::wstring(L"\n"):displayText(doc,s);
            std::wstring_view piece=rendered;
            if(text.empty()&&index&&doc.items[index-1].kind==Kind::Image&&
               s.whiteSpace==WhiteSpaceMode::Normal&&piece.starts_with(L' '))piece.remove_prefix(1);
            if(piece.empty())continue;
            if(stack.back().trackCellContent&&s.visible&&piece.find_first_not_of(L" \t\r\n\f")!=piece.npos)
                stack.back().visibleContent=true;
            used+=piece.size();
            if(used>charLimit)break;
            spans.push_back({{UINT32(text.size()),UINT32(piece.size())},&s});
            text+=piece;
            continue;
        }
        const bool detached=s.kind==Kind::Open&&s.position.outOfFlow();
        const bool inlineBox=s.kind==Kind::Open&&(s.flex.inlineContainer||s.grid.inlineContainer||s.inlineBlock||s.position.inlineBox)&&!stack.back().flex&&!stack.back().grid;
        if(!inlineBox&&(!detached||stack.back().flex||stack.back().grid))flush();
        if(s.kind==Kind::Close){close(index+1);continue;}
        if(s.kind!=Kind::Open||stack.size()>web::domDepthLimit+2)break;
        const bool sharedTop=stack.back().sharedTop;
        stack.back().sharedTop=false;
        if(auto count=reuse(index,sharedTop)){index+=count-1;continue;}
        auto& parent=stack.back();
        auto* flexSlot=parent.flex?parent.flex->find(index):nullptr;
        auto* gridSlot=parent.grid?parent.grid->find(index):nullptr;
        if(flexSlot)y=parent.flex->contentTop;
        if(gridSlot)y=parent.grid->contentTop;
        blocks.push_back({parent.style?parent.box:LayoutBlock::root,index,0,0,lines.size(),0,0,
                          parent.x,parent.width,parent.contentHeight,y,0,0,
                          independentItem(s)&&!flexDepth&&!gridDepth&&!positionDepth&&!scrollDepth&&disclosure.stack.empty()&&stack.size()>2&&!parent.columns&&
                          !(parent.style&&(parent.style->flags&TableRow))});
        if(s.visible&&s.opacity==1&&!detached&&!inlineBox&&stack.size()<=2&&paperBox==LayoutBlock::root&&
           s.backgroundKind==BackgroundKind::Solid&&s.background&&s.backgroundClip==BackgroundBox::Border){
            paper=s.background;
            paperBox=boxes.size();
        }
        blocks.back().incomingMargin=parent.previousMargin;
        Frame containing{0,width,0,nullptr};
        containing.contentHeight=viewportHeight;
        if(detached&&s.position.mode==PositionMode::Absolute){
            for(auto ancestor=stack.rbegin();ancestor!=stack.rend();++ancestor){
                if(!ancestor->style||ancestor->style->position.mode==PositionMode::Static)continue;
                const auto& cb=boxes[ancestor->box];
                containing.width=std::max(0.f,cb.width-2*cb.style->border);
                containing.contentHeight=ancestor->contentHeight<0?-1.f:
                    ancestor->contentHeight+cb.padding[0]+cb.padding[2];
                break;
            }
        }
        Frame gridArea{0,0,0,nullptr};
        if(gridSlot){
            auto& grid=*parent.grid;
            gridArea.width=grid.columns.span(size_t(gridSlot->column),gridSlot->columns);
            bool definite=true;
            for(size_t row=size_t(gridSlot->row);row<size_t(gridSlot->row)+gridSlot->rows;++row){
                const auto& track=grid.rows.tracks[row];
                definite&=track.min.kind==markup::GridSizing::Fixed&&track.max.kind==markup::GridSizing::Fixed&&
                    bool(positionInset(track.min.length,grid.rows.available,width,viewportHeight))&&
                    bool(positionInset(track.max.length,grid.rows.available,width,viewportHeight));
            }
            if(definite||grid.rows.available>=0)gridArea.contentHeight=grid.rows.span(size_t(gridSlot->row),gridSlot->rows);
        }
        const float selectWidth=optionWidth(index);
        auto dimensions=measureBox(doc,s,detached?containing:gridSlot?gridArea:parent,width,viewportHeight,imageElement,selectWidth);
        if(gridSlot){
            gridSlot->margin=dimensions.margin;
            const float horizontal=dimensions.horizontalEdges,vertical=dimensions.verticalEdges;
            if(dimensions.widthFromRatio)gridSlot->autoWidth=false;
            if(dimensions.heightFromRatio)gridSlot->autoHeight=false;
            if(!gridSlot->autoWidth)gridSlot->width=dimensions.width+horizontal;
            else dimensions.width=std::max(0.f,gridSlot->width-horizontal);
            if(gridArea.contentHeight>=0&&gridSlot->autoHeight&&gridSlot->align==FlexAlign::Stretch&&
               !gridSlot->autoMargin[0]&&!gridSlot->autoMargin[2])
                dimensions.height=std::clamp(gridArea.contentHeight-vertical-dimensions.margin[0]-dimensions.margin[2],
                    dimensions.minHeight,dimensions.maxHeight);
        }
        if(detached){
            const auto& in=s.position.inset;
            const auto top=positionInset(in[0],containing.contentHeight,width,viewportHeight);
            const auto right=positionInset(in[1],containing.width,width,viewportHeight);
            const auto bottom=positionInset(in[2],containing.contentHeight,width,viewportHeight);
            const auto left=positionInset(in[3],containing.width,width,viewportHeight);
            const float available=containing.width-left.value_or(0)-right.value_or(0)-
                dimensions.margin[1]-dimensions.margin[3]-dimensions.horizontalEdges;
            if(!imageElement&&!dimensions.widthFromRatio&&resolve(s.width,containing.width,width,viewportHeight,selectWidth)<0)
                dimensions.width=std::clamp(left&&right?std::max(0.f,available):
                    shrinkWidth(index,available),dimensions.minWidth,dimensions.maxWidth);
            if(!imageElement&&top&&bottom&&dimensions.height<0)
                dimensions.height=std::clamp(containing.contentHeight-*top-*bottom-dimensions.margin[0]-
                    dimensions.margin[2]-dimensions.verticalEdges,dimensions.minHeight,dimensions.maxHeight);
        }
        if(!imageElement&&(s.width.intrinsic!=IntrinsicSize::None||s.minWidth.intrinsic!=IntrinsicSize::None||
           s.maxWidth.intrinsic!=IntrinsicSize::None)){
            const auto& basis=detached?containing:gridSlot?gridArea:parent;
            const auto intrinsic=measureIntrinsic(index,basis.width);
            auto contentWidth=[&](BoxLength length,float fallback){
                if(length.intrinsic==IntrinsicSize::Minimum)return intrinsic.minimum;
                if(length.intrinsic==IntrinsicSize::Maximum)return intrinsic.maximum;
                if(length.intrinsic==IntrinsicSize::Fit){
                    const float space=std::max(0.f,basis.width-dimensions.horizontalEdges-
                        dimensions.margin[1]-dimensions.margin[3]);
                    return std::clamp(resolve(length,basis.width,width,viewportHeight,space),
                        intrinsic.minimum,intrinsic.maximum);
                }
                return fallback;
            };
            dimensions.minWidth=contentWidth(s.minWidth,dimensions.minWidth);
            dimensions.maxWidth=std::max(dimensions.minWidth,contentWidth(s.maxWidth,dimensions.maxWidth));
            dimensions.width=std::clamp(contentWidth(s.width,dimensions.width),dimensions.minWidth,dimensions.maxWidth);
        }
        if(selectWidth<0&&inlineBox&&!s.flex.container&&!s.grid.container&&!imageElement&&!dimensions.widthFromRatio&&s.width.unit==SizeUnit::Auto&&
           s.width.intrinsic==IntrinsicSize::None)
            dimensions.width=std::clamp(shrinkWidth(index,dimensions.width),dimensions.minWidth,dimensions.maxWidth);
        if(flexSlot){
            if(parent.flex->column){
                dimensions.width=std::max(0.f,flexSlot->cross-dimensions.horizontalEdges);
                if(!flexSlot->intrinsicMain){
                    dimensions.height=std::max(0.f,flexSlot->main-dimensions.verticalEdges);
                    dimensions.heightFromRatio=false;
                }
            }else{
                const float naturalWidth=dimensions.width;
                dimensions.width=std::max(0.f,flexSlot->main-dimensions.horizontalEdges);
                if(imageElement&&!dimensions.heightFromRatio&&flexSlot->autoCross&&naturalWidth>0&&dimensions.height>=0)
                    dimensions.height=std::clamp(dimensions.height*dimensions.width/naturalWidth,
                        dimensions.minHeight,dimensions.maxHeight);
                if(flexSlot->autoCross&&!dimensions.heightFromRatio&&flexSlot->align==FlexAlign::Stretch&&!parent.flex->wrap&&
                   parent.contentHeight>=0&&!flexSlot->crossMargin.autoBefore&&!flexSlot->crossMargin.autoAfter){
                    dimensions.height=std::clamp(parent.contentHeight-flexSlot->crossMargin.before-
                        flexSlot->crossMargin.after-dimensions.verticalEdges,dimensions.minHeight,dimensions.maxHeight);
                }
            }
        }
        if(dimensions.heightFromRatio)dimensions.height=dimensions.ratioHeight();
        const auto& margin=dimensions.margin;
        const auto& padding=dimensions.padding;
        float boxWidth=dimensions.width+dimensions.horizontalEdges;
        float x=parent.x+margin[3];
        const float remaining=parent.width-margin[1]-margin[3]-boxWidth;
        if(remaining>0&&(s.flags&(AutoLeft|AutoRight))){
            if(s.flags&AutoLeft)x+=remaining*((s.flags&AutoRight)?.5f:1.f);
        }else if((parent.style?parent.style->flags:s.flags)&Rtl)x+=remaining;
        const bool share=parent.style&&!flexSlot&&!gridSlot&&!inlineBox&&normalBlock(s);
        bool shareTop=share&&!padding[0]&&index+1<doc.items.size()&&
                      doc.items[index+1].kind==Kind::Open&&normalBlock(doc.items[index+1]);
        float topMargin=margin[0];
        if(sharedTop){
            topMargin=0;
            blocks.back().sharedTop=true;
        }else if(shareTop){
            // Adjacent margins form one set. Keep both extrema until the
            // entire chain has been visited, including negative margins.
            float positive=std::max(0.f,topMargin),negative=std::min(0.f,topMargin);
            Frame area{0,dimensions.width,0,nullptr};
            for(size_t j=index+1;j<doc.items.size()&&j-index<=domDepthLimit;++j){
                const auto& child=doc.items[j];
                if(child.kind!=Kind::Open||!normalBlock(child))break;
                auto inner=measureBox(doc,child,area,width,viewportHeight,false);
                positive=std::max(positive,inner.margin[0]);
                negative=std::min(negative,inner.margin[0]);
                if(inner.padding[0])break;
                area.width=inner.width;
            }
            topMargin=positive+negative;
        }
        if(!flexSlot&&!gridSlot&&canCollapseSibling(s))
            topMargin=collapseMargins(parent.previousMargin,topMargin)-parent.previousMargin;
        if(!detached&&(s.flags&TableRow)&&parent.columns)topMargin+=parent.rowSpacing;
        if(!detached&&(s.flags&TableCell)&&parent.columns&&parent.style&&(parent.style->flags&TableRow)){
            const float gap=parent.columnSpacing;
            const float track=std::max(0.f,parent.width-gap*(parent.columns+1))/parent.columns;
            const auto& placement=tableTracks.cells[index];
            const auto start=placement.column,end=start+s.columnSpan;
            const auto* edges=parent.columnEdges;
            const float first=(edges?(*edges)[start]:start*track)+(start+1)*gap;
            const float last=(edges?(*edges)[end]:end*track)+end*gap;
            boxWidth=last-first;
            x=parent.tableRtl?parent.x+parent.width-last:parent.x+first;
            y=parent.rowTop;
            const auto row=blocks[parent.box].firstItem;
            if(placement.lastRow>row)spanningCellsEndingAt[placement.lastRow].push_back(boxes.size());
            else parent.cells.push_back(boxes.size());
        }
        std::unique_ptr<SuspendedFlow> inlineFlow;
        if(flexSlot||gridSlot||inlineBox){x=parent.x;topMargin=0;}
        if(inlineBox||detached){
            inlineFlow=std::make_unique<SuspendedFlow>();
            inlineFlow->text=std::move(text);
            inlineFlow->runs=std::move(spans);
            inlineFlow->y=y;
            inlineFlow->margin=margin;
            inlineFlow->detached=detached;
            text.clear();spans.clear();
        }
        y+=topMargin;
        boxes.push_back({x,y,boxWidth,0,&s,s.summaryElement&&parent.style&&parent.style->detailsOpen,padding,margin});
        if((s.flags&Table)&&tableTracks.columns.empty())tableTracks=planTableTracks(doc);
        const unsigned tracks=s.flags&Table?tableTracks.columns[index]:parent.columns;
        const bool rtl=s.flags&Table?bool(s.flags&Rtl):parent.tableRtl;
        y+=s.border+padding[0];
        const float markerSpace=s.summaryElement?s.size+4.f:0.f;
        const float minHeight=s.summaryElement?
            std::min(dimensions.maxHeight,std::max(dimensions.minHeight,s.size*1.25f)):dimensions.minHeight;
        stack.push_back({x+s.border+padding[3]+((s.flags&Rtl)?0.f:markerSpace),
                         std::max(0.f,boxWidth-dimensions.horizontalEdges-markerSpace),boxes.size()-1,&s,
                         dimensions.height,minHeight,dimensions.maxHeight,dimensions.verticalEdges,tracks,rtl,y,y});
        stack.back().firstCharacter=used;
        stack.back().bottomMargin=margin[2];
        stack.back().sharedTop=shareTop;
        stack.back().shareBottom=share&&!padding[2]&&dimensions.height<0&&minHeight==0;
        auto& frame=stack.back();
        // Table rows share their table's fixed track widths, including across row groups.
        const auto& enclosing=stack[stack.size()-2];
        frame.collapsedTable=(s.flags&Table)?s.collapseTableBorders:enclosing.collapsedTable;
        frame.trackCellContent=enclosing.trackCellContent||
            ((s.flags&TableCell)&&s.hideEmptyCells&&!frame.collapsedTable);
        if((s.flags&Table)&&!s.collapseTableBorders){
            frame.columnSpacing=std::min(resolve(s.tableSpacingX,0.f,width,viewportHeight,0.f),frame.width/(tracks+1));
            frame.rowSpacing=resolve(s.tableSpacingY,0.f,width,viewportHeight,0.f);
        }else if(!(s.flags&Table)){
            frame.columnEdges=enclosing.columnEdges;
            frame.columnSpacing=enclosing.columnSpacing;
            frame.rowSpacing=enclosing.rowSpacing;
        }
        if((s.flags&Table)&&tracks&&s.fixedTableLayout&&s.width.unit!=SizeUnit::Auto){
            const auto first=tableTracks.firstRows.find(index);
            const auto columnHints=tableTracks.columnHints.find(index);
            if(first!=tableTracks.firstRows.end()||columnHints!=tableTracks.columnHints.end()){
                const float trackWidth=std::max(0.f,frame.width-frame.columnSpacing*(tracks+1));
                std::vector<float> widths(tracks,-1.f);
                float specified=0;
                unsigned assigned=0;
                if(columnHints!=tableTracks.columnHints.end()){
                    unsigned start=0;
                    for(auto columnIndex:columnHints->second){
                        const auto& column=doc.items[columnIndex];
                        const float hint=resolve(column.width,trackWidth,width,viewportHeight,-1.f);
                        if(hint>=0){
                            std::fill_n(widths.begin()+start,column.columnSpan,hint);
                            specified+=hint*column.columnSpan;
                            assigned+=column.columnSpan;
                        }
                        start+=column.columnSpan;
                    }
                }
                if(first!=tableTracks.firstRows.end())for(auto cellIndex:first->second){
                    const auto& cell=doc.items[cellIndex];
                    const float hint=resolve(cell.width,frame.width,width,viewportHeight,-1.f);
                    if(hint<0)continue;
                    float outer=hint;
                    if(!(cell.flags&BorderBox))outer+=2*cell.border+
                        resolve(cell.padding[1],frame.width,width,viewportHeight,0.f)+
                        resolve(cell.padding[3],frame.width,width,viewportHeight,0.f);
                    const auto start=tableTracks.cells[cellIndex].column,end=start+cell.columnSpan;
                    unsigned unset=0;
                    float remaining=outer-frame.columnSpacing*(cell.columnSpan-1);
                    for(unsigned column=start;column<end;++column){
                        if(widths[column]<0)++unset;
                        else remaining-=widths[column];
                    }
                    if(!unset)continue;
                    remaining=std::max(0.f,remaining);
                    for(unsigned column=start;column<end;++column)
                        if(widths[column]<0)widths[column]=remaining/unset;
                    specified+=remaining;
                    assigned+=unset;
                }
                const float extra=std::max(0.f,trackWidth-specified)/std::max(1u,tracks-assigned);
                const float ratio=specified>trackWidth&&specified>0?trackWidth/specified:1.f;
                auto& edges=tableColumnEdges[index];
                edges.resize(tracks+1);
                for(unsigned column=0;column<tracks;++column){
                    float size=widths[column]<0?extra:widths[column]*ratio;
                    if(assigned==tracks)size+=std::max(0.f,trackWidth-specified)/tracks;
                    edges[column+1]=edges[column]+size;
                }
                frame.columnEdges=&edges;
            }
        }else if((s.flags&Table)&&tracks){
            const bool shrink=s.width.unit==SizeUnit::Auto&&s.width.intrinsic==IntrinsicSize::None&&!flexSlot&&!gridSlot;
            const float resized=sizeAutoTable(frame,index,dimensions,shrink);
            const float shift=frame.width-resized;
            auto& tableBox=boxes[frame.box];
            if(!flexSlot&&!gridSlot&&!inlineBox&&!detached){
                const bool rtlParent=(enclosing.style?enclosing.style->flags:s.flags)&Rtl;
                const float anchor=s.flags&AutoLeft?((s.flags&AutoRight)?.5f:1.f):(s.flags&AutoRight)?0.f:rtlParent?1.f:0.f;
                const float move=shift>0||rtlParent?shift*anchor:0.f;
                tableBox.x+=move;
                frame.x+=move;
            }
            tableBox.width-=shift;
            frame.width=resized;
        }
        if(s.position.mode!=PositionMode::Static)++positionDepth;
        if(s.wheelScrollY())++scrollDepth;
        frame.inlineFlow=std::move(inlineFlow);
        if(s.listMarkerInside&&s.listItem){
            const auto reference=doc.read(s.markerImage());
            const auto url=reference.substr(0,reference.find(L'#'));
            const auto loaded=!url.empty()?doc.images.find(std::wstring(url)):doc.images.end();
            const auto marker=doc.read(s.marker);
            if(loaded!=doc.images.end()&&loaded->second&&used<charLimit){
                Run run{{UINT32(text.size()),1},&s};
                run.imageMarker=true;
                run.objectWidth=s.size*1.35f;
                run.objectHeight=run.baseline=float(s.size);
                spans.push_back(run);
                text.push_back(L'￼');
                ++used;
            }else if(!marker.empty()&&marker.size()<=markerTextLimit){
                const size_t length=marker.size()+(s.customMarkerContent?0:1);
                if(used+length<=charLimit){
                    Run run{{UINT32(text.size()),UINT32(length)},&s};
                    run.textMarker=true;
                    spans.push_back(run);
                    text.append(marker);
                    if(!s.customMarkerContent)text.push_back(L'\u00a0');
                    used+=length;
                }
            }
        }
        if(s.flex.container){
            ++flexDepth;
            const bool shrinkToFit=frame.inlineFlow&&!frame.inlineFlow->detached&&s.width.unit==SizeUnit::Auto;
            makeFlex(frame,index,shrinkToFit);
            if(shrinkToFit){
                float preferred=0,minimum=0;
                const auto& plan=*frame.flex;
                for(const auto& slot:plan.slots){
                    if(plan.column){
                        preferred=std::max(preferred,slot.cross+slot.crossMargin.before+slot.crossMargin.after);
                        minimum=std::max(minimum,slot.minCross);
                    }else{
                        preferred+=slot.base+slot.mainMargin.before+slot.mainMargin.after;
                        minimum=std::max(minimum,slot.minimum);
                    }
                }
                if(!plan.column&&plan.slots.size()>1)preferred+=plan.mainGap*float(plan.slots.size()-1);
                frame.width=std::clamp(std::max(minimum,std::min(frame.width,preferred)),
                    dimensions.minWidth,dimensions.maxWidth);
                boxes[frame.box].width=frame.width+dimensions.horizontalEdges;
                makeFlex(frame,index);
            }
        }else if(s.grid.container){
            ++gridDepth;
            const bool shrink=frame.inlineFlow&&!frame.inlineFlow->detached&&s.width.unit==SizeUnit::Auto;
            makeGrid(frame,index,shrink);
            if(shrink){
                frame.width=std::clamp(std::min(frame.width,frame.grid->columns.extent),
                    dimensions.minWidth,dimensions.maxWidth);
                boxes[frame.box].width=frame.width+dimensions.horizontalEdges;
                makeGrid(frame,index);
            }
        }
    }
    flush();
    while(stack.size()>1){close(0);flush();}
    if(!boxPaintOrder.empty())extendOrder(boxPaintOrder,boxes.size());
    if(!linePaintOrder.empty())extendOrder(linePaintOrder,lines.size());
    if(hasCoupledLayout){
        // Provisional coordinates used during measurement must not extend the scroll range.
        extent=0;
        orderedLines=true;
        for(const auto& box:boxes)extent=std::max(extent,box.y+box.height);
        float bottom=0;
        for(const auto& line:lines){
            if(bottom>line.y)orderedLines=false;
            bottom=line.y+line.height;
            extent=std::max(extent,bottom);
        }
    }
    height=std::max(y,extent);
    finishPositioning(y);
    if(local)inheritScroll(*local);
    else if(previous&&previous!=&doc&&previous->layout)inheritScroll(*previous->layout);
    if(doc.meta.limited)height+=42.f;
    indexOverflowClips();
}

} // namespace web
