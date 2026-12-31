#include "document_forms.h"
#include "../engine/html_time.h"
#include "../engine/html_input.h"
#include "../engine/html_color.h"
#include "../navigation.h"
#include "../engine/network.h"
#include "document_tasks.h"
#include "../engine/markup_text.h"
#include <charconv>
#include <commdlg.h>
#include <bcrypt.h>
#include <limits>

namespace {
bool parseFiniteNumber(std::wstring_view value,double& number){
    if(value.empty())return false;
    size_t i=0;
    if(value[i]==L'+'||value[i]==L'-')++i;
    size_t digits=0;
    while(i<value.size()&&value[i]>=L'0'&&value[i]<=L'9'){++i;++digits;}
    if(i<value.size()&&value[i]==L'.'){
        ++i;
        while(i<value.size()&&value[i]>=L'0'&&value[i]<=L'9'){++i;++digits;}
    }
    if(!digits)return false;
    if(i<value.size()&&(value[i]==L'e'||value[i]==L'E')){
        ++i;
        if(i<value.size()&&(value[i]==L'+'||value[i]==L'-'))++i;
        size_t exponentDigits=0;
        while(i<value.size()&&value[i]>=L'0'&&value[i]<=L'9'){++i;++exponentDigits;}
        if(!exponentDigits)return false;
    }
    if(i!=value.size())return false;
    std::string ascii;
    ascii.reserve(value.size());
    for(wchar_t c:value){if(c>127)return false;ascii+=char(c);}
    auto* begin=ascii.data();
    auto* end=begin+ascii.size();
    if(*begin=='+')++begin;
    auto parsed=std::from_chars(begin,end,number,std::chars_format::general);
    return parsed.ec==std::errc{}&&parsed.ptr==end&&std::isfinite(number);
}
} // namespace

namespace web {
namespace {
RangeState rangeParameters(const Document& doc,const Item& item){
    RangeState state;
    double value=0;
    if(::parseFiniteNumber(doc.read(item.minValue),value))state.minimum=value;
    if(::parseFiniteNumber(doc.read(item.maxValue),value))state.maximum=value;
    if(state.maximum<=state.minimum){
        state.maximum=std::nextafter(state.minimum,std::numeric_limits<double>::infinity());
        if(!std::isfinite(state.maximum)){
            state.maximum=state.minimum;
            state.minimum=std::nextafter(state.maximum,-std::numeric_limits<double>::infinity());
        }
    }
    auto stepText=doc.read(item.stepValue);
    state.anyStep=stepText.size()==3&&
        (stepText[0]==L'a'||stepText[0]==L'A')&&(stepText[1]==L'n'||stepText[1]==L'N')&&
        (stepText[2]==L'y'||stepText[2]==L'Y');
    if(state.anyStep){
        auto increment=std::abs(state.maximum/100-state.minimum/100);
        state.step=increment>0&&std::isfinite(increment)?increment:1;
    }else if(::parseFiniteNumber(stepText,value)&&value>0)state.step=value;
    double current=std::lerp(state.minimum,state.maximum,.5);
    if(auto stored=doc.formValues.find(item.domNodeId);stored!=doc.formValues.end()){
        if(::parseFiniteNumber(stored->second,value))current=value;
    }else if((item.flags&HasValue)&&::parseFiniteNumber(doc.read(item.value),value))current=value;
    current=std::clamp(current,state.minimum,state.maximum);
    if(!state.anyStep){
        long double steps=(static_cast<long double>(current)-state.minimum)/state.step;
        if(std::isfinite(steps))current=double(static_cast<long double>(state.minimum)+std::round(steps)*state.step);
    }
    state.value=std::clamp(current,state.minimum,state.maximum);
    return state;
}
std::wstring rangeNumberText(double value){
    char buffer[64]{};
    auto result=std::to_chars(buffer,buffer+sizeof(buffer),value,std::chars_format::general);
    if(result.ec!=std::errc{})return L"0";
    std::wstring text;
    for(auto at=buffer;at!=result.ptr;++at)text+=wchar_t(*at);
    return text;
}
} // namespace

RangeState rangeState(const Document& doc,const Item& item){return rangeParameters(doc,item);}
bool setRangeValue(Document& doc,const Item& item,double value){
    auto state=rangeParameters(doc,item);
    if(!std::isfinite(value))return false;
    value=std::clamp(value,state.minimum,state.maximum);
    if(!state.anyStep){
        long double steps=(static_cast<long double>(value)-state.minimum)/state.step;
        if(std::isfinite(steps))value=double(static_cast<long double>(state.minimum)+std::round(steps)*state.step);
    }
    value=std::clamp(value,state.minimum,state.maximum);
    auto text=rangeNumberText(value);
    auto stored=doc.formValues.find(item.domNodeId);
    if(stored!=doc.formValues.end()&&stored->second==text)return false;
    doc.formValues[item.domNodeId]=std::move(text);
    return true;
}
} // namespace web

namespace forms {
std::wstring normalizeFormText(std::wstring_view input){
    std::wstring output;
    output.reserve(input.size());
    for(size_t i=0;i<input.size();++i){
        if(input[i]==L'\r'){
            if(i+1<input.size()&&input[i+1]==L'\n')++i;
            output+=L"\r\n";
        }else if(input[i]==L'\n')output+=L"\r\n";
        else output+=input[i];
    }
    return output;
}
std::wstring formFieldValue(const web::Document& doc,const web::Item& field,size_t index){
    if(field.control==web::Control::Text||field.control==web::Control::Color){
        if(auto value=doc.formValues.find(field.domNodeId);value!=doc.formValues.end())return value->second;
        return field.flags&web::HasValue?std::wstring(doc.read(field.value)):L"";
    }
    if(field.control==web::Control::Range){
        if(auto value=doc.formValues.find(field.domNodeId);value!=doc.formValues.end())return value->second;
        return std::to_wstring(web::rangeState(doc,field).value);
    }
    if(field.control==web::Control::TextArea){
        if(auto value=doc.formValues.find(field.domNodeId);value!=doc.formValues.end())return value->second;
        std::wstring value;
        for(size_t i=index+1;i<doc.items.size();++i){
            const auto& child=doc.items[i];
            if(child.kind==web::Kind::Close&&child.controlId==field.controlId)break;
            if(child.controlId!=field.controlId)continue;
            if(child.kind==web::Kind::Text)value+=doc.read(child.text);
            else if(child.kind==web::Kind::Break)value+=L'\n';
        }
        return value;
    }
    if(field.control==web::Control::Checkbox||field.control==web::Control::Radio){
        if(!(field.flags&web::Checked))return {};
        return field.flags&web::HasValue?std::wstring(doc.read(field.value)):L"on";
    }
    if(field.control==web::Control::Select){
        web::DomNodeId selected=0;
        if(auto value=doc.formSelections.find(field.domNodeId);value!=doc.formSelections.end())selected=value->second;
        for(unsigned i=0;i<doc.items.size();++i){
            const auto& option=doc.items[i];
            if(option.control!=web::Control::Select||!(option.flags&web::SelectOption)||option.controlId!=field.controlId)continue;
            if(!(option.flags&web::Disabled)&&
               (selected==option.domNodeId||(!selected&&(option.flags&web::Checked))))
                return std::wstring(doc.read(option.optionValue));
        }
        return {};
    }
    if(field.control==web::Control::Hidden)return field.flags&web::HasValue?std::wstring(doc.read(field.value)):L"";
    if(field.control==web::Control::Button&&(field.flags&web::Submit)){
        if(field.flags&web::HasValue)return std::wstring(doc.read(field.value));
        return {};
    }
    return {};
}
} // namespace forms

namespace {
std::string formEncode(std::wstring_view input){
    const auto bytes=web::markup::utf8(forms::normalizeFormText(input));
    static constexpr char hex[]="0123456789ABCDEF";
    std::string output;
    output.reserve(bytes.size());
    for(unsigned char c:bytes){
        if(c==' ')output+='+';
        else if((c>='0'&&c<='9')||(c>='A'&&c<='Z')||(c>='a'&&c<='z')||
                c=='*'||c=='-'||c=='.'||c=='_')output+=char(c);
        else{
            output+='%';
            output+=hex[c>>4];
            output+=hex[c&15];
        }
    }
    return output;
}
std::wstring_view trimInputSpace(std::wstring_view value){
    auto space=[](wchar_t c){return c==L' '||c==L'\t'||c==L'\r'||c==L'\n'||c==L'\f';};
    while(!value.empty()&&space(value.front()))value.remove_prefix(1);
    while(!value.empty()&&space(value.back()))value.remove_suffix(1);
    return value;
}
bool validEmailAddress(std::wstring_view value){
    auto at=value.find(L'@');
    if(at==value.npos||at==0||at+1==value.size()||value.find(L'@',at+1)!=value.npos)return false;
    auto local=value.substr(0,at),domain=value.substr(at+1);
    if(local.front()==L'.'||local.back()==L'.'||local.find(L"..")!=local.npos||domain.front()==L'.'||domain.back()==L'.')return false;
    constexpr std::wstring_view localMarks=L".!#$%&'*+/=?^_`{|}~-";
    for(wchar_t c:local)
        if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||localMarks.find(c)!=localMarks.npos))return false;
    size_t start=0;
    while(start<domain.size()){
        auto dot=domain.find(L'.',start);
        auto label=domain.substr(start,dot==domain.npos?domain.size()-start:dot-start);
        if(label.empty()||label.front()==L'-'||label.back()==L'-')return false;
        for(wchar_t c:label)
            if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||c==L'-'))return false;
        if(dot==domain.npos)break;
        start=dot+1;
    }
    return true;
}
bool normalizeEmailValue(std::wstring_view value,bool multiple,std::wstring& normalized){
    normalized.clear();
    if(value.empty()||(multiple&&trimInputSpace(value).empty()))return true;
    if(!multiple){
        auto trimmed=trimInputSpace(value);
        normalized.assign(trimmed);
        return normalized.empty()||validEmailAddress(normalized);
    }
    size_t start=0;
    while(start<=value.size()){
        auto comma=value.find(L',',start);
        auto address=trimInputSpace(value.substr(start,comma==value.npos?value.size()-start:comma-start));
        if(!validEmailAddress(address))return false;
        if(!normalized.empty())normalized+=L',';
        normalized.append(address);
        if(comma==value.npos)break;
        start=comma+1;
    }
    return true;
}
bool normalizeUrlValue(std::wstring_view value,std::wstring& normalized){
    normalized.assign(trimInputSpace(value));
    if(normalized.empty())return true;
    for(wchar_t c:normalized)if(c<=0x20||c==0x7f)return false;
    return net::valid(normalized);
}
bool normalizeNumberValue(std::wstring_view value,std::wstring& normalized,double& number){
    normalized.assign(trimInputSpace(value));
    if(normalized.empty()){number=0;return true;}
    return web::htmlNumber(web::markup::utf8(normalized),number);
}
struct NumberConstraints {
    double minimum=0,maximum=0,base=0,step=1;
    bool hasMinimum=false,hasMaximum=false,anyStep=false;
};
NumberConstraints numberConstraints(const web::Document& doc,const web::Item& field){
    NumberConstraints limits;
    auto parse=[&](std::wstring_view raw,double& result){
        return web::temporal(field.textType)?web::temporalValue(field.textType,raw,result):parseFiniteNumber(raw,result);
    };
    limits.hasMinimum=parse(doc.read(field.minValue),limits.minimum);
    limits.hasMaximum=parse(doc.read(field.maxValue),limits.maximum);
    if(limits.hasMinimum)limits.base=limits.minimum;
    else if(field.flags&web::HasValue){
        double initial=0;
        if(parse(doc.read(field.value),initial))limits.base=initial;
    }
    auto stepText=doc.read(field.stepValue);
    limits.anyStep=stepText.size()==3&&
        (stepText[0]==L'a'||stepText[0]==L'A')&&(stepText[1]==L'n'||stepText[1]==L'N')&&(stepText[2]==L'y'||stepText[2]==L'Y');
    double customStep=0;
    if(parseFiniteNumber(stepText,customStep)&&customStep>0)limits.step=customStep;
    if(field.textType==web::TextType::Time||field.textType==web::TextType::LocalDateTime)
        limits.step=customStep>0&&std::isfinite(customStep*1000)?customStep*1000:60000;
    return limits;
}
long double stepTolerance(long double quotient){
    return std::min(1e-7L,std::max(1e-12L,std::abs(quotient)*8*std::numeric_limits<double>::epsilon()));
}
bool numberWithinConstraints(const web::Document& doc,const web::Item& field,double value){
    const auto limits=numberConstraints(doc,field);
    if(field.textType==web::TextType::Time&&limits.hasMinimum&&limits.hasMaximum&&limits.minimum>limits.maximum){
        if(value<limits.minimum&&value>limits.maximum)return false;
    }else{
        if(limits.hasMinimum&&value<limits.minimum)return false;
        if(limits.hasMaximum&&value>limits.maximum)return false;
    }
    if(limits.anyStep)return true;
    long double quotient=(static_cast<long double>(value)-limits.base)/limits.step;
    if(!std::isfinite(quotient))return false;
    return std::abs(quotient-std::round(quotient))<=stepTolerance(quotient);
}
int invalidFormField(const web::Document& doc,unsigned formId){
    for(size_t i=0;i<doc.items.size();++i){
        const auto& field=doc.items[i];
        if(field.kind!=web::Kind::Open||field.formId!=formId||
           (field.flags&(web::Disabled|web::ReadOnly)))continue;
        if(field.fileInput){
            if((field.flags&web::Required)&&!doc.formFiles.contains(field.domNodeId))return int(i);
        }else if(field.control==web::Control::Checkbox){
            if((field.flags&web::Required)&&!(field.flags&web::Checked))return int(i);
        }else if(field.control==web::Control::Radio&&(field.flags&web::Required)){
            auto name=doc.read(field.name);
            bool checked=false;
            for(const auto& candidate:doc.items){
                if(candidate.kind==web::Kind::Open&&candidate.formId==formId&&candidate.control==web::Control::Radio&&
                   (candidate.flags&web::Checked)&&!(candidate.flags&web::Disabled)&&
                   (name.empty()?&candidate==&field:doc.read(candidate.name)==name)){
                    checked=true;break;
                }
            }
            if(!checked)return int(i);
        }else if(field.control==web::Control::Text||field.control==web::Control::TextArea){
            auto value=forms::formFieldValue(doc,field,i);
            if(field.control==web::Control::Text&&field.textType==web::TextType::Email){
                std::wstring normalized;
                if(!normalizeEmailValue(value,field.flags&web::Multiple,normalized))return int(i);
                value=std::move(normalized);
            }else if(field.control==web::Control::Text&&field.textType==web::TextType::Url){
                std::wstring normalized;
                if(!normalizeUrlValue(value,normalized))return int(i);
                value=std::move(normalized);
            }else if(field.control==web::Control::Text&&field.textType==web::TextType::Number){
                std::wstring normalized;
                double number=0;
                if(!normalizeNumberValue(value,normalized,number)||(!normalized.empty()&&!numberWithinConstraints(doc,field,number)))return int(i);
                value=std::move(normalized);
            }
            if(web::temporal(field.textType)&&!value.empty()){
                double number;
                if(!web::temporalValue(field.textType,value,number)||!numberWithinConstraints(doc,field,number))return int(i);
            }
            if((field.flags&web::Required)&&value.empty())return int(i);
            if(!value.empty()&&value.size()<field.minLength&&doc.formValues.contains(field.domNodeId))return int(i);
        }else if(field.control==web::Control::Select&&(field.flags&web::Required)){
            bool selected=false;
            for(const auto& option:doc.items)
                if(option.control==web::Control::Select&&(option.flags&web::SelectOption)&&
                   option.controlId==field.controlId&&(option.flags&web::Checked)&&!(option.flags&web::Disabled)&&
                   !doc.read(option.optionValue).empty()){
                    selected=true;break;
                }
            if(!selected)return int(i);
        }
    }
    return -1;
}
} // namespace

std::optional<std::wstring> forms::steppedValue(const web::Document& doc,unsigned index,int direction){
    if(index>=doc.items.size()||!direction)return {};
    const auto& field=doc.items[index];
    const auto [minimum,maximum,stepBase,step,hasMinimum,hasMaximum,anyStep]=numberConstraints(doc,field);
    if(anyStep)return {};
    if(hasMinimum&&hasMaximum&&minimum>maximum)return {};

    long double base=stepBase,increment=step;
    if(hasMinimum&&hasMaximum){
        auto first=std::ceil((static_cast<long double>(minimum)-base)/increment);
        auto last=std::floor((static_cast<long double>(maximum)-base)/increment);
        if(first>last)return {};
    }
    auto currentText=formFieldValue(doc,field,index);
    double parsedCurrent=0;
    if(!currentText.empty()&&!parseFiniteNumber(currentText,parsedCurrent))parsedCurrent=0;
    long double current=parsedCurrent;
    auto quotient=(current-base)/increment;
    if(!std::isfinite(quotient))return {};
    auto nearest=std::round(quotient);
    auto tolerance=stepTolerance(quotient);
    long double stepIndex;
    if(std::abs(quotient-nearest)>tolerance)
        stepIndex=direction>0?std::floor(quotient)+1:std::ceil(quotient)-1;
    else stepIndex=nearest+direction;
    long double next=base+stepIndex*increment;
    if(hasMinimum&&next<minimum){
        auto first=std::ceil((static_cast<long double>(minimum)-base)/increment);
        next=base+first*increment;
    }
    if(hasMaximum&&next>maximum){
        auto last=std::floor((static_cast<long double>(maximum)-base)/increment);
        next=base+last*increment;
    }
    if(!std::isfinite(next)||(direction>0&&next<current)||(direction<0&&next>current))return {};
    double value=static_cast<double>(next);
    if(!std::isfinite(value))return {};
    char encoded[64]{};
    auto converted=std::to_chars(encoded,encoded+sizeof(encoded),value,std::chars_format::general);
    if(converted.ec!=std::errc{})return {};
    std::wstring text;
    text.reserve(size_t(converted.ptr-encoded));
    for(auto at=encoded;at!=converted.ptr;++at)text.push_back(wchar_t(*at));
    if(text==currentText)return {};
    return text;
}

static bool formRequestAt(const web::Document& doc,int submitIndex,std::wstring& url,std::wstring& method,std::string& body,POINT local){
    if(submitIndex<0||size_t(submitIndex)>=doc.items.size())return false;
    const auto& submitter=doc.items[submitIndex];
    bool submitButton=submitter.control==web::Control::Button&&(submitter.flags&web::Submit);
    bool implicitInput=submitter.control==web::Control::Text;
    if(submitter.kind!=web::Kind::Open||(!submitButton&&!implicitInput)||
       (submitter.flags&web::Disabled)||!submitter.formId||submitter.formDialog||!submitter.formValid)return false;
    method=submitter.formPost?L"POST":L"GET";
    url=std::wstring(doc.read(submitter.formAction));
    if(url.empty()&&!tabs.empty())url=tabs[active].location;
    if(!net::valid(url))return false;
    body.clear();
    auto encoding=submitter.formPost?submitter.formEncoding:web::FormEncoding::Url;
    std::string boundary;
    if(encoding==web::FormEncoding::Multipart){
        unsigned char random[16];
        if(BCryptGenRandom(nullptr,random,sizeof(random),BCRYPT_USE_SYSTEM_PREFERRED_RNG)!=0)return false;
        constexpr char hex[]="0123456789abcdef";
        for(auto byte:random){boundary+=hex[byte>>4];boundary+=hex[byte&15];}
    }
    auto quote=[](std::wstring_view name){
        std::string result;
        for(char c:web::markup::utf8(name)){
            if(c=='"')result+="%22";
            else if(c=='\r')result+="%0D";
            else if(c=='\n')result+="%0A";
            else result+=c;
        }
        return result;
    };
    bool first=true;
    auto appendPair=[&](std::wstring_view name,std::wstring_view value,const web::FileSelection* file=nullptr){
        if(encoding==web::FormEncoding::Multipart){
            body+="--"+boundary+"\r\nContent-Disposition: form-data; name=\""+quote(forms::normalizeFormText(name))+"\"";
            if(file){
                body+="; filename=\""+quote(file->name)+"\"\r\nContent-Type: application/octet-stream\r\n\r\n";
                if(file->bytes.size()>web::formLimit||body.size()>web::formLimit-file->bytes.size())return false;
                body+=file->bytes;
            }else body+="\r\n\r\n"+web::markup::utf8(forms::normalizeFormText(value));
            body+="\r\n";
            return body.size()<=web::formLimit;
        }
        if(encoding==web::FormEncoding::Plain){
            body+=web::markup::utf8(forms::normalizeFormText(name))+"="+web::markup::utf8(forms::normalizeFormText(value))+"\r\n";
            return body.size()<=65536;
        }
        if(!first)body+='&';
        first=false;
        body+=formEncode(name);
        body+='=';
        body+=formEncode(value);
        return body.size()<=65536;
    };
    for(size_t i=0;i<doc.items.size();++i){
        const auto& field=doc.items[i];
        if(field.formId!=submitter.formId||(field.flags&web::Disabled))continue;
        if(int(i)==submitIndex&&submitButton&&field.imageAlt.length){
            std::wstring prefix(doc.read(field.name));
            if(!prefix.empty())prefix+=L'.';
            if(!appendPair(prefix+L"x",std::to_wstring(local.x))||
               !appendPair(prefix+L"y",std::to_wstring(local.y)))return false;
            continue;
        }
        if(doc.read(field.name).empty())continue;
        // Options carry the select's name and form owner in document order.
        if(field.control==web::Control::Select){
            if((field.flags&web::SelectOption)&&(field.flags&web::Checked)&&
               !appendPair(doc.read(field.name),doc.read(field.optionValue)))return false;
            continue;
        }
        if((field.control==web::Control::Checkbox||field.control==web::Control::Radio)&&!(field.flags&web::Checked))continue;
        bool hidden=field.control==web::Control::Hidden&&field.kind==web::Kind::Text;
        if(!hidden&&field.kind!=web::Kind::Open)continue;
        if(field.fileInput){
            const web::FileSelection empty;
            auto found=doc.formFiles.find(field.domNodeId);
            const auto& file=found==doc.formFiles.end()?empty:found->second;
            if(!appendPair(doc.read(field.name),file.name,&file))return false;
            continue;
        }
        if(field.control==web::Control::Button&&int(i)!=submitIndex)continue;
        if(field.control==web::Control::Button&&!(field.flags&web::Submit))continue;
        if(field.control!=web::Control::Text&&field.control!=web::Control::TextArea&&
           field.control!=web::Control::Checkbox&&field.control!=web::Control::Radio&&
           field.control!=web::Control::Button&&field.control!=web::Control::Range&&
           field.control!=web::Control::Color&&field.control!=web::Control::Hidden)continue;
        auto value=forms::formFieldValue(doc,field,i);
        if(field.control==web::Control::Text&&field.textType==web::TextType::Email){
            std::wstring normalized;
            if(normalizeEmailValue(value,field.flags&web::Multiple,normalized))value=std::move(normalized);
        }else if(field.control==web::Control::Text&&field.textType==web::TextType::Url){
            std::wstring normalized;
            if(normalizeUrlValue(value,normalized))value=std::move(normalized);
        }else if(field.control==web::Control::Text&&field.textType==web::TextType::Number){
            std::wstring normalized;
            double number=0;
            if(normalizeNumberValue(value,normalized,number))value=std::move(normalized);
        }
        if(web::temporal(field.textType)){
            std::wstring normalized;
            double number;
            web::temporalValue(field.textType,value,number,&normalized);
            value=std::move(normalized);
        }
        if(hidden&&CompareStringOrdinal(doc.read(field.name).data(),int(field.name.length),L"_charset_",9,TRUE)==CSTR_EQUAL)value=L"UTF-8";
        if(!appendPair(doc.read(field.name),value))return false;
    }
    if(!boundary.empty()){
        body+="--"+boundary+"--\r\n";
        if(body.size()>web::formLimit)return false;
    }
    if(method==L"GET"){
        auto fragment=url.find(L'#');
        auto suffix=fragment==url.npos?std::wstring{}:url.substr(fragment);
        if(fragment!=url.npos)url.resize(fragment);
        auto query=url.find(L'?');
        if(query!=url.npos)url.resize(query);
        url+=L'?';
        url.append(body.begin(),body.end());
        url+=suffix;
        body.clear();
    }
    return url.size()<=32767;
}
bool buildFormRequest(const web::Document& doc,int index,std::wstring& url,std::wstring& method,std::string& body){
    return formRequestAt(doc,index,url,method,body,{});
}
static bool submitAt(HWND window,int submitIndex,POINT local){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return false;
    auto& doc=*tab.response->document;
    if(submitIndex<0||size_t(submitIndex)>=doc.items.size())return false;
    const auto& submitter=doc.items[submitIndex];
    bool submitButton=submitter.control==web::Control::Button&&(submitter.flags&web::Submit);
    bool implicitInput=submitter.control==web::Control::Text;
    if(submitter.kind!=web::Kind::Open||(!submitButton&&!implicitInput))return false;
    if(!submitter.formId||(submitter.flags&web::Disabled))return true;
    if(!(submitter.flags&web::NoValidate)){
        if(int invalid=invalidFormField(doc,submitter.formId);invalid>=0){
            const auto& field=doc.items[invalid];
            auto value=forms::formFieldValue(doc,field,invalid);
            bool tooShort=(field.control==web::Control::Text||field.control==web::Control::TextArea)&&
                          !value.empty()&&value.size()<field.minLength&&doc.formValues.contains(field.domNodeId);
            auto message=web::temporal(field.textType)&&!value.empty()?L"Enter a valid date or time within the allowed range.":
                tooShort?L"This field is shorter than its minimum length.":
                field.control==web::Control::Text&&field.textType==web::TextType::Email&&!value.empty()
                    ?(field.flags&web::Multiple?L"Enter valid email addresses.":L"Enter a valid email address.")
                    :field.control==web::Control::Text&&field.textType==web::TextType::Url&&!value.empty()
                        ?L"Enter a valid HTTP or HTTPS URL."
                        :field.control==web::Control::Text&&field.textType==web::TextType::Number&&!value.empty()
                            ?L"Enter a valid number within the allowed range."
                            :L"Please complete the required field before submitting this form.";
            MessageBoxW(window,message,L"NanoByte",MB_OK|MB_ICONWARNING);
            focusFormControl(window,invalid);
            return true;
        }
    }
    if(submitter.formDialog){
        // A dialog submission must never fall back to a network request.
        auto ancestors=doc.domEventPath(submitter.formId);
        for(auto id:ancestors){
            auto dialog=std::find_if(doc.items.begin(),doc.items.end(),[&](const auto& item){
                return item.kind==web::Kind::Open&&item.dialogElement&&item.domNodeId==id;
            });
            if(dialog==doc.items.end())continue;
            dialog->dialogClosed=true;
            doc.focusedControl=~0u;
            doc.focusedNode=doc.focusedLink=0;
            doc.hasSelection=doc.findActive=false;
            doc.invalidateLayout();
            doc.previousLayout.reset();
            InvalidateRect(window,nullptr,FALSE);
            break;
        }
        return true;
    }
    std::wstring url,method;
    std::string body;
    if(!formRequestAt(doc,submitIndex,url,method,body,local)){
        MessageBoxW(window,L"This form cannot be submitted by the current preview.",L"NanoByte",MB_OK|MB_ICONWARNING);
        return true;
    }
    auto encoding=submitter.formPost?submitter.formEncoding:web::FormEncoding::Url;
    bool newContext=bool(submitter.flags&web::FormNewContext);
    bool privateMode=tab.privateMode;
    if(newContext)newTab(window,false,privateMode);
    navigate(window,std::move(url),true,std::move(method),std::move(body),encoding);
    return true;
}

bool submitForm(HWND window,int index){return submitAt(window,index,{});}

bool forms::submitFormOnEnter(HWND window,web::Document& doc,int controlIndex){
    if(controlIndex<0||size_t(controlIndex)>=doc.items.size())return true;
    const auto& control=doc.items[size_t(controlIndex)];
    if(control.control!=web::Control::Text||!control.formId)return true;
    for(size_t i=0;i<doc.items.size();++i){
        const auto& candidate=doc.items[i];
        if(candidate.kind==web::Kind::Open&&candidate.formId==control.formId&&
           candidate.control==web::Control::Button&&(candidate.flags&web::Submit)){
            if(!(candidate.flags&web::Disabled))activateFormControl(int(i));
            return true;
        }
    }
    int blockingInputs=0,onlyInput=-1;
    for(size_t i=0;i<doc.items.size();++i){
        const auto& candidate=doc.items[i];
        if(candidate.kind==web::Kind::Open&&candidate.formId==control.formId&&
           candidate.control==web::Control::Text){
            ++blockingInputs;
            onlyInput=int(i);
        }
    }
    if(blockingInputs==1&&onlyInput==controlIndex)submitForm(window,controlIndex);
    return true;
}

bool resetForm(HWND window,int resetIndex){
    auto& tab=tabs[active];
    if(!tab.response||!tab.response->document)return false;
    auto& doc=*tab.response->document;
    if(resetIndex<0||size_t(resetIndex)>=doc.items.size())return false;
    const auto& resetter=doc.items[resetIndex];
    if(resetter.kind!=web::Kind::Open||resetter.control!=web::Control::Button||!(resetter.flags&web::Reset))return false;
    if(!resetter.formId||(resetter.flags&web::Disabled))return true;
    auto formId=resetter.formId;
    hideFormEditor(window);
    for(auto& item:doc.items){
        if(item.formId!=formId)continue;
        if(item.fileInput)doc.formFiles.erase(item.domNodeId);
        if(item.control==web::Control::Text||item.control==web::Control::TextArea||item.control==web::Control::Range||item.control==web::Control::Color)
            doc.formValues.erase(item.domNodeId);
        if(item.control==web::Control::Select&&item.kind==web::Kind::Open)
            doc.formSelections.erase(item.domNodeId);
        if(item.control==web::Control::Checkbox||item.control==web::Control::Radio||
           (item.control==web::Control::Select&&(item.flags&web::SelectOption))){
            if(item.flags&web::InitialChecked)item.flags|=web::Checked;
            else item.flags&=~web::Checked;
        }
    }
    doc.invalidateLayout();
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool selectFormOption(int selectIndex,int optionIndex){
    auto& tab=tabs[active];
    if(!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||selectIndex<0||optionIndex<0||size_t(selectIndex)>=doc->items.size()||
       size_t(optionIndex)>=doc->items.size())return false;
    const auto& select=doc->items[selectIndex];
    auto& option=doc->items[optionIndex];
    if((select.flags&web::Disabled)||select.kind!=web::Kind::Open||select.control!=web::Control::Select||
       option.control!=web::Control::Select||!(option.flags&web::SelectOption)||
       (option.flags&web::Disabled)||option.controlId!=select.controlId)return false;
    const auto target=select.domNodeId;
    auto notify=[&]{
        doc->invalidateLayout();
        doc->dispatch(target,web::DomEventType::Input);
        doc->dispatch(target,web::DomEventType::Change);
    };
    if(select.flags&web::Multiple){
        option.flags^=web::Checked;
        notify();
        return true;
    }
    if(option.flags&web::Checked)return true;
    auto current=doc->formSelections.find(select.domNodeId);
    if(current!=doc->formSelections.end()&&current->second==option.domNodeId)return true;
    for(size_t i=0;i<doc->items.size();++i){
        auto& candidate=doc->items[i];
        if(candidate.control==web::Control::Select&&(candidate.flags&web::SelectOption)&&candidate.controlId==select.controlId){
            if(int(i)==optionIndex)candidate.flags|=web::Checked;
            else candidate.flags&=~web::Checked;
        }
    }
    doc->formSelections[select.domNodeId]=option.domNodeId;
    notify();
    return true;
}
bool openSelectMenu(HWND window,int selectIndex,int x,int y){
    auto& tab=tabs[active];
    if(!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||selectIndex<0||size_t(selectIndex)>=doc->items.size())return false;
    const auto& select=doc->items[selectIndex];
    if(select.kind!=web::Kind::Open||select.control!=web::Control::Select)return false;
    bool multiple=select.flags&web::Multiple;
    std::vector<unsigned> options;
    unsigned selected=std::numeric_limits<unsigned>::max();
    web::DomNodeId selectedNode=0;
    if(!multiple)if(auto current=doc->formSelections.find(select.domNodeId);current!=doc->formSelections.end())selectedNode=current->second;
    for(unsigned i=0;i<doc->items.size();++i){
        const auto& item=doc->items[i];
        if(item.control!=web::Control::Select||!(item.flags&web::SelectOption)||item.controlId!=select.controlId)continue;
        options.push_back(i);
        if(!multiple&&selected==std::numeric_limits<unsigned>::max()&&
           ((selectedNode&&item.domNodeId==selectedNode)||(!selectedNode&&(item.flags&web::Checked))))selected=i;
    }
    if(options.empty())return false;
    std::vector<MenuRow> rows;
    constexpr size_t visibleLimit=24;
    auto count=std::min(options.size(),visibleLimit);
    rows.reserve(count+(options.size()>count));
    int initial=-1,firstEnabled=-1;
    for(size_t i=0;i<count;++i){
        auto index=options[i];
        auto label=std::wstring(doc->read(doc->items[index].text));
        if(label.size()>130)label=label.substr(0,127)+L"...";
        bool checked=multiple?(doc->items[index].flags&web::Checked):index==selected;
        bool disabled=doc->items[index].flags&web::Disabled;
        if(firstEnabled<0&&!disabled)firstEnabled=int(i);
        if(initial<0&&checked&&!disabled)initial=int(i);
        rows.push_back({int(index+1),checked?L"\u2713  "+label:L"    "+label,L"",
                        disabled});
    }
    if(initial<0)initial=firstEnabled;
    if(options.size()>count)rows.push_back({-1,L"More options are outside this preview",L""});
    POINT anchor{x,y};
    ClientToScreen(window,&anchor);
    auto command=trackPopup(window,anchor,std::move(rows),230,false,initial);
    if(command>0)selectFormOption(selectIndex,command-1);
    if(command>0)InvalidateRect(window,nullptr,FALSE);
    return true;
}
namespace {
bool readSelectedFile(const wchar_t* path,size_t remaining,web::FileSelection& selected){
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    struct Close { HANDLE h; ~Close(){CloseHandle(h);} } close{file};
    LARGE_INTEGER size{};
    if(GetFileType(file)!=FILE_TYPE_DISK||!GetFileSizeEx(file,&size)||size.QuadPart<0||
       static_cast<unsigned long long>(size.QuadPart)>remaining)return false;
    selected.bytes.resize(size_t(size.QuadPart));
    DWORD n=0;
    if(!ReadFile(file,selected.bytes.data(),DWORD(selected.bytes.size()),&n,nullptr)||n!=selected.bytes.size())return false;
    std::wstring_view full(path);
    selected.name=full.substr(full.find_last_of(L"\\/")+1);
    return !selected.name.empty();
}
void pickFile(HWND window,const std::shared_ptr<web::Document>& doc,web::DomNodeId id){
    wchar_t path[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize=sizeof(dialog);
    dialog.hwndOwner=window;
    dialog.lpstrFile=path;
    dialog.nMaxFile=DWORD(std::size(path));
    dialog.lpstrTitle=L"Choose a file for this form";
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT;
    if(!GetOpenFileNameW(&dialog))return;
    // The modal dialog pumps messages. Discard the selection after navigation.
    if(size_t(active)>=tabs.size()||!tabs[active].response||tabs[active].response->document!=doc)return;
    size_t remaining=web::formLimit-4096;
    for(auto& [key,entry]:doc->formFiles)if(key!=id)remaining-=std::min(remaining,entry.bytes.size());
    web::FileSelection selected;
    if(!readSelectedFile(path,remaining,selected)){
        MessageBoxW(window,L"Cannot read the file or the form exceeds its 4 MiB limit.",L"NanoByte",MB_OK|MB_ICONWARNING);
        return;
    }
    doc->formFiles.insert_or_assign(id,std::move(selected));
    doc->invalidateLayout();
    doc->dispatch(id,web::DomEventType::Input);
    doc->dispatch(id,web::DomEventType::Change);
    InvalidateRect(window,nullptr,FALSE);
}
}
static void chooseInputColor(HWND window,const std::shared_ptr<web::Document>& doc,int index){
    const auto& item=doc->items[index];
    auto id=item.domNodeId;
    unsigned rgb=web::simpleColor(forms::formFieldValue(*doc,item,index));
    COLORREF custom[16]{};
    CHOOSECOLORW picker{};
    picker.lStructSize=sizeof(picker);
    picker.hwndOwner=window;
    picker.rgbResult=RGB(rgb>>16,(rgb>>8)&255,rgb&255);
    picker.lpCustColors=custom;
    picker.Flags=CC_RGBINIT|CC_FULLOPEN;
    if(!ChooseColorW(&picker)||tabs.empty()||!tabs[active].response||tabs[active].response->document!=doc)return;
    const auto selected=picker.rgbResult;
    unsigned next=(GetRValue(selected)<<16)|(GetGValue(selected)<<8)|GetBValue(selected);
    if(rgb==next)return;
    doc->formValues.insert_or_assign(id,web::colorValue(next));
    doc->invalidateLayout();
    doc->dispatch(id,web::DomEventType::Input);
    doc->dispatch(id,web::DomEventType::Change);
    InvalidateRect(window,nullptr,FALSE);
}
bool activateFormControl(int index){return activateFormControl(index,{});}
bool activateFormControl(int index,POINT local){
    auto& tab=tabs[active];
    if(!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||index<0||size_t(index)>=doc->items.size())return false;
    auto& control=doc->items[index];
    if(control.kind!=web::Kind::Open||(control.flags&(web::Disabled|web::Inert)))return false;
    const auto target=control.domNodeId;
    using E=web::DomEventType;
    if(control.control==web::Control::Color){
        if(target&&doc->dispatch(target,E::Click))chooseInputColor(GetParent(edit),doc,index);
        return true;
    }
    if(control.control==web::Control::Button){
        if(!target||!doc->dispatch(target,E::Click))return true;
        if(tabs.empty()||!tabs[active].response||tabs[active].response->document!=doc||
           size_t(index)>=doc->items.size()||doc->items[index].domNodeId!=target)return true;
        const auto& button=doc->items[index];
        auto window=GetParent(edit);
        if(button.fileInput)pickFile(window,doc,target);
        else if(button.flags&web::Reset)resetForm(window,index);
        else if(button.flags&web::Submit)submitAt(window,index,local);
        return true;
    }
    if(control.summaryElement){
        if(!doc->dispatch(target,E::Click))return true;
        for(int i=index-1;i>=0;--i){
            auto& owner=doc->items[i];
            if(!owner.detailsElement||owner.kind!=web::Kind::Open||owner.domNodeId!=control.parentDomNodeId)continue;
            owner.detailsOpen=!owner.detailsOpen;
            if(owner.detailsOpen&&owner.name.length){
                auto group=doc->read(owner.name);
                for(auto& peer:doc->items){
                    if(&peer==&owner||peer.kind!=web::Kind::Open||!peer.detailsElement||
                       !peer.detailsOpen||doc->read(peer.name)!=group)continue;
                    peer.detailsOpen=false;
                    document_tasks::toggle(GetParent(edit),*doc,peer.domNodeId);
                }
            }
            doc->hasSelection=doc->findActive=false;
            doc->invalidateLayout();
            doc->previousLayout.reset();
            document_tasks::toggle(GetParent(edit),*doc,owner.domNodeId);
            return true;
        }
        return false;
    }
    const bool radio=control.control==web::Control::Radio;
    if(!radio&&control.control!=web::Control::Checkbox)return false;
    const bool checked=control.flags&web::Checked;
    if(radio&&checked){
        doc->dispatch(target,E::Click);
        return true;
    }
    // Click handlers observe the new state. Cancellation restores the group.
    std::vector<size_t> previous;
    if(radio){
        auto name=doc->read(control.name);
        if(!name.empty())for(auto& item:doc->items)
            if(item.kind==web::Kind::Open&&item.formId==control.formId&&item.control==web::Control::Radio&&
               (item.flags&web::Checked)&&doc->read(item.name)==name){
                previous.push_back(&item-doc->items.data());
                item.flags&=~web::Checked;
            }
    }
    control.flags^=web::Checked;
    if(!doc->dispatch(target,E::Click)){
        control.flags^=web::Checked;
        for(auto i:previous)doc->items[i].flags|=web::Checked;
        return true;
    }
    doc->dispatch(target,E::Input);
    doc->dispatch(target,E::Change);
    return true;
}

#ifdef BROWSER_SMOKE_TEST
bool checkTemporalForm(web::Document& doc){
    std::vector<int> fields;
    for(size_t i=0;i<doc.items.size();++i)
        if(doc.items[i].kind==web::Kind::Open&&web::temporal(doc.items[i].textType))fields.push_back(int(i));
    if(fields.size()!=5)return false;
    auto id=doc.items[fields.front()].formId;
    if(invalidFormField(doc,id)>=0)return false;
    std::wstring url,method;
    std::string body;
    if(!buildFormRequest(doc,fields.front(),url,method,body)||
       body!="d=2024-02-29&m=&w=2020-W53&t=23%3A30&l=2024-03-01T09%3A00%3A00.12")return false;
    auto accepts=[&](size_t index,const wchar_t* value){
        auto node=doc.items[fields[index]].domNodeId;
        doc.formValues[node]=value;
        bool valid=invalidFormField(doc,id)<0;
        doc.formValues.erase(node);
        return valid;
    };
    return !accepts(0,L"")&&!accepts(0,L"2024-02-28")&&!accepts(0,L"2024-03-04")&&
        accepts(0,L"2024-03-02")&&!accepts(1,L"0000-01")&&accepts(1,L"2025-01")&&
        !accepts(2,L"2021-W53")&&accepts(2,L"2021-W01")&&
        !accepts(3,L"12:00")&&!accepts(3,L"23:01")&&accepts(3,L"01:15")&&
        !accepts(4,L"1900-02-29T12:00")&&accepts(4,L"2000-02-29T12:00:00.001")&&
        !accepts(4,L"2025-01-01T12:00Z");
}
#endif
