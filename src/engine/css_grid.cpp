#include "css_grid.h"
#include "css_values.h"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace web::markup {
std::vector<Name> cssComponents(Name value,char separator){
    std::vector<Name> parts;
    char quote=0;
    unsigned depth=0,brackets=0;
    size_t start=0;
    auto add=[&](size_t end){
        auto part=trim(value.substr(start,end-start));
        if(separator||!part.empty())parts.push_back(part);
        start=end+1;
    };
    for(size_t i=0;i<value.size();++i){
        const char c=value[i];
        if(quote){
            if(c=='\\'&&i+1<value.size())++i;
            else if(c==quote)quote=0;
        }else if(c=='"'||c=='\'')quote=c;
        else if(c=='(')++depth;
        else if(c==')'){if(!depth)return {};--depth;}
        else if(c=='[')++brackets;
        else if(c==']'){if(!brackets)return {};--brackets;}
        else if(!depth&&!brackets&&(separator?c==separator:c==' '||c=='\t'||c=='\r'||c=='\n'||c=='\f'))add(i);
    }
    if(quote||depth||brackets)return {};
    add(value.size());
    return parts;
}

namespace {
bool nameValue(Name raw){
    if(raw.empty()||raw=="auto"||raw=="span"||raw.size()>64)return false;
    if(raw[0]>='0'&&raw[0]<='9')return false;
    return std::all_of(raw.begin(),raw.end(),[](unsigned char c){
        return c>=128||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-';
    });
}
std::optional<int> integer(Name raw){
    if(raw.starts_with('+'))raw.remove_prefix(1);
    if(raw.empty())return {};
    int value=0;
    auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),value);
    if(error!=std::errc{}||end!=raw.data()+raw.size())return {};
    return value;
}
std::optional<GridBreadth> breadth(Name raw,int font){
    auto folded=lower(raw);
    raw=folded;
    if(raw=="auto")return GridBreadth{};
    if(raw=="min-content")return GridBreadth{GridSizing::MinContent,{},0};
    if(raw=="max-content")return GridBreadth{GridSizing::MaxContent,{},0};
    if(raw.ends_with("fr")){
        raw.remove_suffix(2);
        float v=0;
        auto [end,error]=std::from_chars(raw.data(),raw.data()+raw.size(),v);
        if(error==std::errc{}&&end==raw.data()+raw.size()&&std::isfinite(v)&&v>=0)
            return GridBreadth{GridSizing::Fraction,{},std::min(v,10000.f)};
        return {};
    }
    if(raw.starts_with("fit-content(")&&raw.ends_with(')')){
        auto v=boxLength(raw.substr(12,raw.size()-13),font);
        if(v&&v->unit!=SizeUnit::Auto)return GridBreadth{GridSizing::FitContent,*v,0};
        return {};
    }
    auto value=boxLength(raw,font);
    if(value&&value->unit!=SizeUnit::Auto)return GridBreadth{GridSizing::Fixed,*value,0};
    return {};
}
double fixed(const GridBreadth& value,GridSpace space){
    if(value.kind!=GridSizing::Fixed)return 0;
    const auto& n=value.length;
    switch(n.unit){
    case SizeUnit::Pixels:return n.value;
    case SizeUnit::Percent:return std::max(0.,space.available)*n.value*.01;
    case SizeUnit::ViewWidth:return space.width*n.value*.01;
    case SizeUnit::ViewHeight:return space.height*n.value*.01;
    case SizeUnit::Calculated:return std::max(0.,n.value+
        (std::max(0.,space.available)*n.percent+space.width*n.vw+space.height*n.vh)*.01);
    default:return 0;
    }
}
bool tracksImpl(Name raw,int font,GridSpace space,GridTracks& output,bool repeating=false){
    auto tokens=cssComponents(raw);
    if(tokens.empty())return false;
    for(size_t token=0;token<tokens.size();++token){
        auto part=tokens[token];
        auto folded=lower(part);
        if(part.starts_with('[')&&part.ends_with(']')){
            for(auto name:cssComponents(part.substr(1,part.size()-2))){
                if(!nameValue(name))return false;
                output.names.back().emplace_back(name);
            }
            continue;
        }
        if(folded.starts_with("repeat(")&&part.ends_with(')')){
            if(repeating)return false;
            auto args=cssComponents(part.substr(7,part.size()-8),',');
            if(args.size()!=2)return false;
            GridTracks group;
            if(!tracksImpl(args[1],font,space,group,true)||group.tracks.empty())return false;
            const bool automatic=args[0]=="auto-fill"||args[0]=="auto-fit";
            int repeats=1;
            if(automatic&&space.available>=0){
                double needed=space.gap*double(group.tracks.size());
                for(const auto& track:group.tracks)needed+=std::max(1.,std::max(fixed(track.min,space),fixed(track.max,space)));
                double reserved=0;
                for(const auto& track:output.tracks)
                    reserved+=std::max(fixed(track.min,space),fixed(track.max,space))+space.gap;
                for(size_t j=token+1;j<tokens.size();++j){
                    GridTracks tail;
                    if(tracksImpl(tokens[j],font,space,tail,true))
                        for(const auto& track:tail.tracks)
                            reserved+=std::max(fixed(track.min,space),fixed(track.max,space))+space.gap;
                }
                repeats=int(std::clamp(std::floor((space.available+space.gap-reserved)/needed),1.,double(gridTrackLimit)));
            }else if(!automatic){
                auto count=integer(args[0]);
                if(!count||*count<1)return false;
                repeats=std::min(*count,int(gridTrackLimit));
            }
            repeats=std::min(repeats,int((gridTrackLimit-output.tracks.size())/group.tracks.size()));
            for(int i=0;i<repeats;++i){
                auto& head=output.names.back();
                head.insert(head.end(),group.names[0].begin(),group.names[0].end());
                for(size_t j=0;j<group.tracks.size();++j){
                    auto track=group.tracks[j];
                    track.collapsible=args[0]=="auto-fit";
                    output.tracks.push_back(track);
                    output.names.push_back(group.names[j+1]);
                }
            }
            continue;
        }
        GridTrack track;
        if(folded.starts_with("minmax(")&&part.ends_with(')')){
            auto args=cssComponents(part.substr(7,part.size()-8),',');
            if(args.size()!=2)return false;
            auto min=breadth(args[0],font),max=breadth(args[1],font);
            if(!min||!max||min->kind==GridSizing::Fraction||min->kind==GridSizing::FitContent)return false;
            track={*min,*max,false};
        }else{
            auto size=breadth(part,font);
            if(!size)return false;
            track={size->kind==GridSizing::Fraction||size->kind==GridSizing::FitContent?GridBreadth{}:*size,*size,false};
        }
        if(output.tracks.size()==gridTrackLimit)return false;
        output.tracks.push_back(track);output.names.emplace_back();
    }
    return true;
}
}

std::optional<GridTracks> parseGridTracks(Name raw,int font,GridSpace space){
    raw=trim(raw);
    GridTracks tracks;
    if(raw.empty()||raw=="none")return tracks;
    return tracksImpl(raw,font,space,tracks)?std::optional<GridTracks>(std::move(tracks)):std::nullopt;
}

std::optional<GridLineValue> parseGridLine(Name raw){
    if(trim(raw)=="auto"||trim(raw).empty())return GridLineValue{};
    auto tokens=cssComponents(raw);
    if(tokens.empty()||tokens.size()>3)return {};
    GridLineValue line;
    bool span=false,numberSeen=false;
    for(auto part:tokens){
        if(part=="span"&&!span)span=true;
        else if(auto value=integer(part);value&&!numberSeen&&*value&&std::abs(double(*value))<=double(gridTrackLimit)){
            line.line=*value;numberSeen=true;
        }else if(line.name.empty()&&nameValue(part))line.name=part;
        else return {};
    }
    if(span){
        if(line.line<0)return {};
        line.span=unsigned(std::max(1,line.line));
        line.line=0;
    }
    return line;
}

std::optional<GridAreas> parseGridAreas(Name raw){
    GridAreas result;
    if(raw.empty()||raw=="none")return result;
    auto lines=cssComponents(raw);
    if(lines.empty()||lines.size()>gridTrackLimit)return {};
    std::vector<size_t> counts;
    for(size_t r=0;r<lines.size();++r){
        auto line=lines[r];
        if(line.size()<2||(line.front()!='"'&&line.front()!='\'')||line.back()!=line.front())return {};
        auto cells=cssComponents(line.substr(1,line.size()-2));
        if(r==0)result.columns=cells.size();
        if(cells.empty()||cells.size()!=result.columns||cells.size()>gridTrackLimit)return {};
        for(size_t c=0;c<cells.size();++c){
            auto cell=cells[c];
            if(cell.find_first_not_of('.')==cell.npos)continue;
            if(!nameValue(cell))return {};
            auto found=std::find_if(result.named.begin(),result.named.end(),[&](const auto& area){return area.name==cell;});
            if(found==result.named.end()){result.named.push_back({std::string(cell),r,c,1,1});counts.push_back(1);}
            else{
                auto index=size_t(found-result.named.begin());
                if(c<found->column)return {};
                found->rows=std::max(found->rows,r-found->row+1);
                found->columns=std::max(found->columns,c-found->column+1);
                ++counts[index];
            }
        }
    }
    result.rows=lines.size();
    for(size_t i=0;i<counts.size();++i)if(counts[i]!=result.named[i].rows*result.named[i].columns)return {};
    return result;
}
} // namespace web::markup
