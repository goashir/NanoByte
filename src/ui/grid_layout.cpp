#include "grid_layout.h"
#include "document_layout.h"
#include <algorithm>
#include <bitset>
#include <cmath>
#include <numeric>

namespace web {
namespace {
using markup::GridSizing;
using markup::GridBreadth;
using markup::gridTrackLimit;
using markup::Name;

float margins(const GridSlot& slot,bool horizontal){
    return horizontal?slot.margin[1]+slot.margin[3]:slot.margin[0]+slot.margin[2];
}

int lineIndex(const markup::GridLineValue& spec,const GridAxis& axis,bool ending){
    if(!spec.name.empty()){
        const auto& lines=axis.explicitTracks.names;
        const auto wanted=spec.name+(ending?"-end":"-start");
        auto find=[&](const std::string& name)->int{
            int occurrence=std::max(1,std::abs(spec.line));
            for(size_t n=0;n<lines.size();++n){
                const auto index=spec.line<0?lines.size()-1-n:n;
                if(std::find(lines[index].begin(),lines[index].end(),name)!=lines[index].end()&&!--occurrence)
                    return int(index);
            }
            return -1;
        };
        const int exact=find(spec.name);
        return exact>=0?exact:find(wanted);
    }
    if(!spec.line)return -1;
    return spec.line>0?spec.line-1:std::max(0,int(axis.explicitCount)+1+spec.line);
}

void resolveAxis(Name start,Name end,const GridAxis& axis,int& position,size_t& span){
    const auto first=markup::parseGridLine(start).value_or(markup::GridLineValue{});
    const auto last=markup::parseGridLine(end).value_or(markup::GridLineValue{});
    int a=first.span?-1:lineIndex(first,axis,false);
    int b=last.span?-1:lineIndex(last,axis,true);
    auto namedSpan=[&](int origin,const markup::GridLineValue& spec,int direction){
        if(spec.name.empty())return int(std::max(1u,spec.span));
        const auto& lines=axis.explicitTracks.names;
        int remaining=int(spec.span),i=origin+direction;
        for(;i>=0&&i<int(lines.size());i+=direction){
            if(std::find(lines[i].begin(),lines[i].end(),spec.name)!=lines[i].end()&&!--remaining)return std::abs(i-origin);
        }
        return std::max(1,std::abs(i-origin)+remaining-1);
    };
    if(a>=0&&last.span)b=a+namedSpan(a,last,1);
    if(b>=0&&first.span)a=std::max(0,b-namedSpan(b,first,-1));
    if(a>=0&&b>=0){
        if(a>b)std::swap(a,b);
        position=a;span=size_t(std::max(1,b-a));
    }else if(a>=0){position=a;span=1;}
    else if(b>=0){position=std::max(0,b-1);span=1;}
    else {position=-1;span=size_t(std::max({1u,first.span,last.span}));}
    if(position>=0)position=std::min(position,int(gridTrackLimit-1));
    span=std::clamp(span,size_t(1),gridTrackLimit-(position>=0?size_t(position):0));
}

float alignment(FlexAlign align,float free){
    if(align==FlexAlign::End)return free;
    if(align==FlexAlign::Center)return free*.5f;
    return 0;
}
}

void GridAxis::ensure(size_t count){
    count=std::min(count,gridTrackLimit);
    while(tracks.size()<count){
        const size_t index=tracks.size();
        if(index<explicitTracks.tracks.size())tracks.push_back(explicitTracks.tracks[index]);
        else if(!implicitTracks.tracks.empty())
            tracks.push_back(implicitTracks.tracks[(index-explicitTracks.tracks.size())%implicitTracks.tracks.size()]);
        else tracks.emplace_back();
    }
}

float GridAxis::span(size_t start,size_t count) const{
    if(start>=sizes.size()||!count)return 0;
    size_t end=std::min(sizes.size(),start+count)-1;
    return offsets[end]+sizes[end]-offsets[start];
}

GridSlot* GridLayout::find(size_t item){
    auto slot=std::lower_bound(slots.begin(),slots.end(),item,[](const GridSlot& value,size_t index){return value.first<index;});
    return slot!=slots.end()&&slot->first==item?&*slot:nullptr;
}

void GridLayout::resolvePlacement(GridSlot& slot,const Item& item,const Document& doc,
                                  const GridAxis& columns,const GridAxis& rows,const markup::GridAreas& areas){
    auto areaName=markup::utf8(doc.read(item.grid.area));
    if(!areaName.empty()){
        auto found=std::find_if(areas.named.begin(),areas.named.end(),[&](const auto& area){return area.name==areaName;});
        if(found!=areas.named.end()){
            slot.column=int(found->column);slot.row=int(found->row);slot.columns=found->columns;slot.rows=found->rows;
        }else{
            resolveAxis(areaName,areaName,columns,slot.column,slot.columns);
            resolveAxis(areaName,areaName,rows,slot.row,slot.rows);
        }
    }
    if(item.grid.columnStart.length||item.grid.columnEnd.length)
        resolveAxis(markup::utf8(doc.read(item.grid.columnStart)),markup::utf8(doc.read(item.grid.columnEnd)),
                    columns,slot.column,slot.columns);
    if(item.grid.rowStart.length||item.grid.rowEnd.length)
        resolveAxis(markup::utf8(doc.read(item.grid.rowStart)),markup::utf8(doc.read(item.grid.rowEnd)),
                    rows,slot.row,slot.rows);
}

void GridLayout::place(){
    std::array<std::bitset<gridTrackLimit>,gridTrackLimit> occupied{};
    std::vector<size_t> order(slots.size());
    std::iota(order.begin(),order.end(),0);
    std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return slots[a].order<slots[b].order;});
    auto fits=[&](size_t row,size_t col,const GridSlot& slot){
        if(row+slot.rows>gridTrackLimit||col+slot.columns>gridTrackLimit)return false;
        auto mask=std::bitset<gridTrackLimit>{}.set();
        mask=(mask>>(gridTrackLimit-slot.columns))<<col;
        for(size_t r=row;r<row+slot.rows;++r)if((occupied[r]&mask).any())return false;
        return true;
    };
    auto occupy=[&](GridSlot& slot,size_t row,size_t col){
        slot.row=int(std::min(row,gridTrackLimit-slot.rows));
        slot.column=int(std::min(col,gridTrackLimit-slot.columns));
        rows.ensure(size_t(slot.row)+slot.rows);columns.ensure(size_t(slot.column)+slot.columns);
        auto mask=std::bitset<gridTrackLimit>{}.set();
        mask=(mask>>(gridTrackLimit-slot.columns))<<size_t(slot.column);
        for(size_t r=size_t(slot.row);r<size_t(slot.row)+slot.rows;++r)occupied[r]|=mask;
    };
    rows.ensure(std::max(size_t(1),rows.explicitCount));columns.ensure(std::max(size_t(1),columns.explicitCount));
    for(const auto& slot:slots){
        columns.ensure(slot.column<0?slot.columns:size_t(slot.column)+slot.columns);
        rows.ensure(slot.row<0?slot.rows:size_t(slot.row)+slot.rows);
    }
    for(auto i:order){
        auto& slot=slots[i];
        if(slot.row>=0&&slot.column>=0)occupy(slot,size_t(slot.row),size_t(slot.column));
    }
    // Place items locked to the major axis before filling the remaining cells.
    for(auto i:order){
        auto& slot=slots[i];
        const int major=columnFlow?slot.column:slot.row;
        const int minor=columnFlow?slot.row:slot.column;
        if(major<0||minor>=0)continue;
        const auto count=columnFlow?slot.rows:slot.columns;
        for(size_t j=0;j+count<=gridTrackLimit;++j){
            size_t row=columnFlow?j:size_t(major),col=columnFlow?size_t(major):j;
            if(fits(row,col,slot)||j+count==gridTrackLimit){occupy(slot,row,col);break;}
        }
    }
    const size_t minorCount=columnFlow?rows.tracks.size():columns.tracks.size();
    size_t cursorMajor=0,cursorMinor=0;
    size_t budget=gridTrackLimit*gridTrackLimit*8;
    for(auto i:order){
        auto& slot=slots[i];
        if(slot.row>=0&&slot.column>=0)continue;
        const int definite=columnFlow?slot.row:slot.column;
        const size_t majorSpan=columnFlow?slot.columns:slot.rows,minorSpan=columnFlow?slot.rows:slot.columns;
        size_t major=dense?0:cursorMajor,minor=dense?0:cursorMinor;
        if(definite>=0){
            if(!dense&&size_t(definite)<minor)++major;
            minor=size_t(definite);
        }
        while(major+majorSpan<=gridTrackLimit&&budget){
            if(minor+minorSpan>minorCount){++major;minor=definite>=0?size_t(definite):0;continue;}
            const size_t row=columnFlow?minor:major,col=columnFlow?major:minor;
            --budget;
            if(fits(row,col,slot))break;
            if(definite>=0)++major;
            else ++minor;
        }
        occupy(slot,columnFlow?minor:major,columnFlow?major:minor);
        if(!dense){cursorMajor=major;cursorMinor=minor;}
    }
}

void GridLayout::sizeAxis(GridAxis& axis,bool horizontal){
    const auto count=axis.tracks.size();
    if(!count)return;
    axis.sizes.assign(count,0);
    axis.offsets.assign(count,0);
    std::vector<float> maximum(count,1e9f),fraction(count,0);
    std::vector<bool> active(count,true);
    std::vector<bool> occupied(count);
    auto start=[&](const GridSlot& slot){return size_t(horizontal?slot.column:slot.row);};
    auto spanCount=[&](const GridSlot& slot){return horizontal?slot.columns:slot.rows;};
    for(const auto& slot:slots)for(size_t i=start(slot);i<std::min(count,start(slot)+spanCount(slot));++i)occupied[i]=true;
    auto resolved=[&](const GridBreadth& value){return std::max(0.f,positionInset(value.length,axis.available,vw,vh).value_or(0));};
    for(size_t i=0;i<count;++i){
        const auto& track=axis.tracks[i];
        if(track.collapsible&&!occupied[i]){active[i]=false;maximum[i]=0;continue;}
        if(track.min.kind==GridSizing::Fixed)axis.sizes[i]=resolved(track.min);
        if(track.max.kind==GridSizing::Fixed||track.max.kind==GridSizing::FitContent){
            if(positionInset(track.max.length,axis.available,vw,vh))
                maximum[i]=std::max(axis.sizes[i],resolved(track.max));
        }
        if(track.max.kind==GridSizing::Fraction)fraction[i]=track.max.fraction;
    }
    auto activeGap=[&](size_t begin,size_t end){
        unsigned n=0;
        for(size_t i=begin;i<end;++i)if(active[i])++n;
        return n>1?axis.gap*float(n-1):0.f;
    };
    std::vector<const GridSlot*> order;
    for(const auto& slot:slots)order.push_back(&slot);
    std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return spanCount(*a)<spanCount(*b);});
    for(unsigned pass=0;pass<2;++pass)for(auto slot:order){
        const size_t begin=start(*slot),end=std::min(count,begin+spanCount(*slot));
        float have=activeGap(begin,end);
        for(size_t i=begin;i<end;++i)have+=axis.sizes[i];
        const float min=(horizontal?slot->minWidth:slot->minHeight)+margins(*slot,horizontal);
        const float wanted=(horizontal?slot->preferredWidth:slot->preferredHeight)+margins(*slot,horizontal);
        bool flexInSpan=false;
        for(size_t i=begin;i<end;++i)flexInSpan|=fraction[i]>0;
        const auto hasIntrinsic=[&](size_t i){
            auto kind=pass?axis.tracks[i].max.kind:axis.tracks[i].min.kind;
            if(!active[i]||axis.sizes[i]+.001f>=maximum[i]||
               (pass&&flexInSpan&&axis.available>=0))return false;
            return kind!=GridSizing::Fixed||!positionInset(
                (pass?axis.tracks[i].max:axis.tracks[i].min).length,axis.available,vw,vh);
        };
        float contribution=pass?wanted:min;
        if(pass&&begin+1==end&&axis.tracks[begin].max.kind==GridSizing::MinContent)contribution=min;
        if(!pass&&begin+1==end&&axis.tracks[begin].min.kind==GridSizing::MaxContent)contribution=wanted;
        float extra=std::max(0.f,contribution-have);
        for(unsigned iteration=0;extra>.001f&&iteration<gridTrackLimit;++iteration){
            unsigned shares=0;
            for(size_t i=begin;i<end;++i)if(hasIntrinsic(i))++shares;
            if(!shares)break;
            const float share=extra/float(shares);
            float applied=0;
            for(size_t i=begin;i<end;++i)if(hasIntrinsic(i)){
                const float delta=std::min(share,maximum[i]-axis.sizes[i]);
                axis.sizes[i]+=delta;applied+=delta;
            }
            extra-=applied;
            if(applied<.001f)break;
        }
    }
    const float gaps=activeGap(0,count);
    if(axis.available>=0){
        std::vector<bool> frozen(count);
        for(size_t i=0;i<count;++i)frozen[i]=fraction[i]<=0;
        for(size_t iteration=0;iteration<count;++iteration){
            float free=axis.available-gaps,total=0;
            for(size_t i=0;i<count;++i)if(frozen[i])free-=axis.sizes[i];else total+=fraction[i];
            if(total<=0)break;
            const float unit=std::max(0.f,free)/std::max(1.f,total);
            bool changed=false;
            for(size_t i=0;i<count;++i)if(!frozen[i]&&axis.sizes[i]>fraction[i]*unit){frozen[i]=true;changed=true;}
            if(!changed){
                for(size_t i=0;i<count;++i)if(!frozen[i])axis.sizes[i]=fraction[i]*unit;
                break;
            }
        }
    }else{
        float unit=0;
        for(size_t i=0;i<count;++i)if(fraction[i]>0)unit=std::max(unit,axis.sizes[i]/fraction[i]);
        for(size_t i=0;i<count;++i)if(fraction[i]>0)axis.sizes[i]=unit*fraction[i];
    }
    float occupiedSize=std::accumulate(axis.sizes.begin(),axis.sizes.end(),gaps);
    float extra=axis.available<0?0:axis.available-occupiedSize;
    if(axis.align==FlexAlign::Stretch&&extra>0){
        unsigned autoTracks=0;
        for(size_t i=0;i<count;++i)if(active[i]&&axis.tracks[i].max.kind==GridSizing::Auto)++autoTracks;
        if(autoTracks)for(size_t i=0;i<count;++i)if(active[i]&&axis.tracks[i].max.kind==GridSizing::Auto)
            axis.sizes[i]+=extra/float(autoTracks);
        if(autoTracks){occupiedSize+=extra;extra=0;}
    }
    const size_t visible=std::count(active.begin(),active.end(),true);
    float before=alignment(axis.align,extra),between=0;
    if(extra>0&&visible){
        if(axis.align==FlexAlign::Between&&visible>1)between=extra/float(visible-1);
        else if(axis.align==FlexAlign::Around){between=extra/float(visible);before=between*.5f;}
        else if(axis.align==FlexAlign::Evenly){between=extra/float(visible+1);before=between;}
    }
    float cursor=before;
    bool seen=false;
    for(size_t i=0;i<count;++i){
        if(active[i]&&seen)cursor+=axis.gap+between;
        axis.offsets[i]=cursor;
        if(active[i]){cursor+=axis.sizes[i];seen=true;}
    }
    axis.extent=axis.available<0?occupiedSize:axis.available;
}

void GridLayout::sizeColumns(){
    sizeAxis(columns,true);
    for(auto& slot:slots){
        const auto available=std::max(0.f,columns.span(size_t(slot.column),slot.columns)-margins(slot,true));
        if(slot.autoWidth){
            const bool stretch=slot.justify==FlexAlign::Stretch&&!slot.autoMargin[1]&&!slot.autoMargin[3];
            slot.width=std::clamp(stretch?available:std::min(available,slot.preferredWidth),slot.minWidth,slot.maxWidth);
        }
    }
}

void GridLayout::sizeRows(){
    baselines.assign(rows.tracks.size(),0);
    std::vector<float> descent(rows.tracks.size(),0);
    for(const auto& slot:slots)if(slot.measured&&slot.rows==1&&slot.align==FlexAlign::Baseline&&
       !slot.autoMargin[0]&&!slot.autoMargin[2]){
        const size_t row=size_t(slot.row);
        baselines[row]=std::max(baselines[row],slot.baseline+slot.margin[0]);
        descent[row]=std::max(descent[row],slot.height-slot.baseline+slot.margin[2]);
    }
    for(auto& slot:slots)if(slot.measured&&slot.rows==1&&slot.align==FlexAlign::Baseline&&
       !slot.autoMargin[0]&&!slot.autoMargin[2]){
        const size_t row=size_t(slot.row);
        slot.preferredHeight=std::max(slot.preferredHeight,baselines[row]+descent[row]-margins(slot,false));
    }
    sizeAxis(rows,false);
    for(auto& slot:slots)if(slot.autoHeight&&slot.align==FlexAlign::Stretch&&!slot.autoMargin[0]&&!slot.autoMargin[2])
        slot.height=std::clamp(rows.span(size_t(slot.row),slot.rows)-margins(slot,false),slot.minHeight,slot.maxHeight);
}

float GridLayout::x(const GridSlot& slot) const{
    const float span=columns.span(size_t(slot.column),slot.columns);
    const float free=span-slot.width-margins(slot,true);
    const size_t before=rtl?1:3,after=rtl?3:1;
    float shift=slot.margin[before];
    if(slot.autoMargin[before]||slot.autoMargin[after]){
        if(slot.autoMargin[before])shift+=std::max(0.f,free)*(slot.autoMargin[after]?.5f:1.f);
    }else shift+=alignment(slot.justify,free);
    const float start=columns.offsets[size_t(slot.column)]+shift;
    return rtl?columns.extent-start-slot.width:start;
}

float GridLayout::y(const GridSlot& slot) const{
    const float free=rows.span(size_t(slot.row),slot.rows)-slot.height-margins(slot,false);
    float shift=slot.margin[0];
    if(slot.autoMargin[0]||slot.autoMargin[2]){
        if(slot.autoMargin[0])shift+=std::max(0.f,free)*(slot.autoMargin[2]?.5f:1.f);
    }else if(slot.align==FlexAlign::Baseline&&slot.rows==1&&size_t(slot.row)<baselines.size())
        shift=baselines[size_t(slot.row)]-slot.baseline;
    else shift+=alignment(slot.align,free);
    return rows.offsets[size_t(slot.row)]+shift;
}
} // namespace web
