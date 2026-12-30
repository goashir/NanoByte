#pragma once
#include "../engine/css_grid.h"

namespace web {
struct GridAxis {
    using TrackList=markup::GridTracks;
    TrackList explicitTracks,implicitTracks;
    std::vector<markup::GridTrack> tracks;
    std::vector<float> sizes,offsets;
    float available=-1,gap=0,extent=0;
    FlexAlign align=FlexAlign::Stretch;
    size_t explicitCount=0;
    void ensure(size_t count);
    float span(size_t start,size_t count) const;
};
struct GridSlot {
    size_t first=0,end=0,box=0,firstLine=0,endLine=0;
    int column=-1,row=-1;
    size_t columns=1,rows=1;
    int order=0;
    bool anonymous=false,measured=false,autoWidth=true,autoHeight=true;
    float minWidth=0,preferredWidth=0,minHeight=0,preferredHeight=0,maxWidth=1e9f,maxHeight=1e9f;
    float width=0,height=0,baseline=0;
    std::array<float,4> margin{};
    std::array<bool,4> autoMargin{};
    FlexAlign justify=FlexAlign::Stretch,align=FlexAlign::Stretch;
};
class GridLayout {
public:
    GridAxis columns,rows;
    std::vector<GridSlot> slots;
    std::vector<float> baselines;
    float contentTop=0,vw=0,vh=0;
    bool columnFlow=false,dense=false,rtl=false;
    GridSlot* find(size_t item);
    void place();
    void sizeColumns();
    void sizeRows();
    float x(const GridSlot& slot) const;
    float y(const GridSlot& slot) const;
    static void resolvePlacement(GridSlot& slot,const Item& item,const Document& doc,
                                 const GridAxis& columns,const GridAxis& rows,const markup::GridAreas& areas);
private:
    void sizeAxis(GridAxis& axis,bool horizontal);
};
} // namespace web
