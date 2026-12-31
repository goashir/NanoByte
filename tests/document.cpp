#include "../src/engine/html_select.h"
#include "../src/ui/controls.h"
#include "../src/ui/document_layout.h"
#include "../src/ui/flex_layout.h"
#include "../src/ui/document_graphics.h"
#include "../src/engine/network.h"
#include "../src/engine/css_values.h"
#include "../src/engine/markup.h"
#include "../src/ui/grid_layout.h"

bool checkTableLayout(const web::Document& doc){
    if(!web::documentGraphics().init())return false;
    web::Layout layout;
    layout.build(doc,800,600,1,nullptr);
    std::vector<const web::Box*> cells;
    for(const auto& box:layout.boxes)
        if(box.style->flags&web::TableCell)cells.push_back(&box);
    if(cells.size()!=7)return false;
    return cells[0]->x>cells[1]->x&&cells[0]->y==cells[1]->y&&cells[0]->width>0&&cells[1]->width>0&&
           std::abs(cells[0]->width+cells[1]->width-474)<.01f&&
           std::abs(cells[0]->x-cells[1]->x-cells[1]->width-2)<.01f&&
           cells[0]->width==cells[2]->width&&cells[1]->width==cells[3]->width&&
           cells[2]->x>cells[3]->x&&cells[2]->y==cells[3]->y&&cells[2]->height==cells[3]->height&&
           cells[2]->height>cells[0]->height&&cells[4]->width==476&&
           std::abs(cells[4]->y-cells[2]->y-cells[2]->height-2)<.01f&&cells[5]->x<cells[6]->x&&cells[5]->width==237&&cells[6]->width==237;
}
bool checkFormControls(const web::Document& doc){
    if(!web::documentGraphics().init())return false;
    web::Layout layout;
    layout.build(doc,800,600,1,nullptr);
    std::vector<const web::Box*> controls;
    for(const auto& box:layout.boxes)if(box.style->control!=web::Control::None)controls.push_back(&box);
    if(controls.size()!=9)return false;
    // Inline controls wrap at the line boundary, and textarea baselines are
    // independent of the current text and selection.
    web::Layout wide;
    wide.build(doc,960,600,1,nullptr);
    std::vector<const web::Box*> areas;
    for(const auto& box:wide.boxes)if(box.style->control==web::Control::TextArea)areas.push_back(&box);
    if(areas.size()!=2||areas[0]->y!=areas[1]->y||areas[0]->x>=areas[1]->x)return false;
    auto hasText=[&](std::wstring_view value){
        return std::any_of(doc.items.begin(),doc.items.end(),[&](const auto& item){
            return item.kind==web::Kind::Text&&!(item.flags&web::SelectOption)&&doc.read(item.text)==value;
        });
    };
    return controls[0]->style->control==web::Control::Text&&controls[0]->width==166&&controls[1]->x>=controls[0]->x+controls[0]->width&&controls[0]->y==controls[1]->y&&hasText(L"nanobyte")&&
           controls[1]->style->control==web::Control::Text&&hasText(L"••••••")&&!hasText(L"secret")&&
           controls[2]->style->control==web::Control::Checkbox&&(controls[2]->style->flags&web::Checked)&&controls[2]->width==14&&
           controls[3]->style->control==web::Control::Radio&&(controls[3]->style->flags&web::Checked)&&
           controls[4]->style->control==web::Control::Radio&&!(controls[4]->style->flags&web::Checked)&&
           controls[5]->style->control==web::Control::TextArea&&controls[5]->width==156&&controls[5]->height==40&&hasText(L"first line\nsecond line")&&
           controls[6]->style->control==web::Control::Select&&hasText(L"Blue")&&!hasText(L"Red")&&
           controls[7]->style->control==web::Control::Button&&hasText(L"Send")&&
           controls[8]->style->control==web::Control::TextArea;
}
bool checkRequiredSelects(HWND window,web::Document& doc){
    std::vector<size_t> fields;
    int submit=-1,reset=-1;
    for(size_t i=0;i<doc.items.size();++i){
        const auto& item=doc.items[i];
        if(item.kind!=web::Kind::Open)continue;
        if(item.control==web::Control::Select)fields.push_back(i);
        if(item.flags&web::Submit)submit=int(i);
        if(item.flags&web::Reset)reset=int(i);
    }
    if(fields.size()!=8||submit<0||reset<0)return false;
    for(size_t i=0;i<fields.size();++i)
        if(web::selectValueMissing(doc,fields[i])!=(i==0||i==6))return false;
    auto submitted=[&](std::string_view expected){
        std::wstring url,method;
        std::string body;
        return buildFormRequest(doc,submit,url,method,body)&&body==expected;
    };
    const auto list=fields[6];
    if(list+2>=doc.items.size()||!submitted("a=&b=&c=&d=&e=&h=Yes"))return false;
    if(!selectFormOption(int(list),int(list+1))||web::selectValueMissing(doc,list)||
       web::displayText(doc,doc.items[list+2])!=L"None"||!submitted("a=&b=&c=&d=&e=&g=None&h=Yes"))return false;
    return resetForm(window,reset)&&web::selectValueMissing(doc,list)&&
           web::displayText(doc,doc.items[list+2]).empty()&&submitted("a=&b=&c=&d=&e=&h=Yes");
}
bool checkFormSelectInteraction(HWND,web::Document& doc){
    int selectIndex=-1,red=-1,blue=-1;
    const web::Item* visible=nullptr;
    for(unsigned i=0;i<doc.items.size();++i){
        const auto& item=doc.items[i];
        if(item.kind==web::Kind::Open&&item.control==web::Control::Select)selectIndex=int(i);
        if(item.kind==web::Kind::Text&&item.control==web::Control::Select){
            if(item.flags&web::SelectOption){
                auto label=doc.read(item.text);
                if(label==L"Red"&&doc.read(item.optionValue)==L"red")red=int(i);
                if(label==L"Blue"&&doc.read(item.optionValue)==L"blue"&&(item.flags&web::Checked))blue=int(i);
            }else visible=&item;
        }
    }
    if(selectIndex<0||red<0||blue<0||!visible||web::displayText(doc,*visible)!=L"Blue")return false;
    const web::Box* field=nullptr;
    for(const auto& box:doc.layout->boxes)if(box.style==&doc.items[selectIndex]){field=&box;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    int x=int(std::lround((field->x+field->width*.5f)*doc.layout->scale));
    int y=top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset;
    if(formControlAt(x,y)!=selectIndex)return false;
    if(!selectFormOption(selectIndex,red)||doc.layout||web::displayText(doc,*visible)!=L"Red"||
       !(doc.items[red].flags&web::Checked)||(doc.items[blue].flags&web::Checked))return false;
    if(!selectFormOption(selectIndex,blue)||doc.layout||web::displayText(doc,*visible)!=L"Blue"||
       !(doc.items[blue].flags&web::Checked)||(doc.items[red].flags&web::Checked))return false;
    return true;
}
bool checkFormSubmissionRequest(HWND,web::Document& doc){
    int submitIndex=-1;
    for(unsigned i=0;i<doc.items.size();++i)
        if(doc.items[i].kind==web::Kind::Open&&doc.items[i].control==web::Control::Button&&
           (doc.items[i].flags&web::Submit)){submitIndex=int(i);break;}
    if(submitIndex<0||!doc.layout)return false;
    const web::Box* field=nullptr;
    for(const auto& box:doc.layout->boxes)if(box.style==&doc.items[submitIndex]){field=&box;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    int x=int(std::lround((field->x+field->width*.5f)*doc.layout->scale));
    int y=top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset;
    if(formControlAt(x,y)!=submitIndex)return false;
    std::wstring url,method;
    std::string body;
    if(!buildFormRequest(doc,submitIndex,url,method,body)||method!=L"POST"||!url.ends_with(L"/submit"))return false;
    constexpr std::string_view expected[]={"q=nanobyte","password=secret","agree=yes","choice=one",
        "note=typed+first%0D%0Atyped+second","color=blue","go=send","empty=empty+area","token=abc","_charset_=UTF-8","special=*%7E+%2B%0D%0Aline",
        "fa=%D8%B3%D9%84%D8%A7%D9%85"};
    if(!std::all_of(std::begin(expected),std::end(expected),[&](auto field){return body.find(field)!=body.npos;}))return false;
    auto post=doc.items[submitIndex].formPost;
    auto savedAction=doc.items[submitIndex].formAction;
    auto oldLength=doc.text.size();
    std::wstring action=url+L"?old=1#anchor";
    doc.text.append(action);
    doc.items[submitIndex].formAction={unsigned(oldLength),unsigned(action.size())};
    doc.items[submitIndex].formPost=false;
    std::wstring getUrl,getMethod;
    std::string getBody;
    bool getOk=buildFormRequest(doc,submitIndex,getUrl,getMethod,getBody)&&getMethod==L"GET"&&getBody.empty()&&
               getUrl.find(L"q=nanobyte")!=std::wstring::npos&&
               getUrl.find(L"color=blue")!=std::wstring::npos;
    doc.items[submitIndex].formAction=savedAction;
    doc.text.resize(oldLength);
    getOk=getOk&&getUrl.find(L"old=1")==getUrl.npos&&getUrl.ends_with(L"#anchor");
    doc.items[submitIndex].formPost=post;
    return getOk;
}
bool checkFormControlInteraction(HWND window,web::Document& doc){
    if(!doc.layout)return false;
    const web::Box* checkbox=nullptr;
    const web::Box* firstRadio=nullptr;
    const web::Box* secondRadio=nullptr;
    for(const auto& box:doc.layout->boxes){
        if(box.style->control==web::Control::Checkbox)checkbox=&box;
        if(box.style->control==web::Control::Radio){
            if(!firstRadio)firstRadio=&box;
            else secondRadio=&box;
        }
    }
    if(!checkbox||!firstRadio||!secondRadio)return false;
    auto point=[&](const web::Box& box){
        int top=full?0:(header?px(bookmarksBar?128:96):0);
        return POINT{int(std::lround((box.x+box.width*.5f)*doc.layout->scale)),
                     top+int(std::lround((box.y+box.height*.5f)*doc.layout->scale))-tabs[active].viewport.offset};
    };
    auto check=point(*checkbox),first=point(*firstRadio),second=point(*secondRadio);
    auto checkboxIndex=int(checkbox->style-doc.items.data());
    auto firstIndex=int(firstRadio->style-doc.items.data());
    auto secondIndex=int(secondRadio->style-doc.items.data());
    auto& firstItem=doc.items[firstIndex];
    auto& secondItem=doc.items[secondIndex];
    if(formControlAt(check.x,check.y)!=checkboxIndex||formControlAt(first.x,first.y)!=firstIndex||
       formControlAt(second.x,second.y)!=secondIndex||!(firstItem.flags&web::Checked)||(secondItem.flags&web::Checked))return false;
    auto click=[&](POINT point){
        auto coordinates=MAKELPARAM(point.x,point.y);
        SendMessage(window,WM_LBUTTONDOWN,0,coordinates);
        SendMessage(window,WM_LBUTTONUP,0,coordinates);
    };
    bool wasChecked=doc.items[checkboxIndex].flags&web::Checked;
    using E=web::DomEventType;
    const auto id=doc.items[checkboxIndex].domNodeId;
    auto path=doc.domEventPath(id);
    if(path.size()<2)return false;
    std::string order;
    auto& events=doc.events();
    events.add(path.back(),E::Click,[&](auto&){order+='C';},true,true);
    events.add(id,E::Click,[&](auto& e){
        if(bool(doc.items[checkboxIndex].flags&web::Checked)!=wasChecked)order+='T';
        e.preventDefault();
    },false,true);
    events.add(path.back(),E::Click,[&](auto&){order+='B';},false,true);
    events.add(id,E::Input,[&](auto&){order+='I';},false,true);
    events.add(path.back(),E::Change,[&](auto&){order+='H';},false,true);
    click(check);
    if(order!="CTB"||bool(doc.items[checkboxIndex].flags&web::Checked)!=wasChecked)return false;
    events.add(secondItem.domNodeId,E::Click,[](auto& e){e.preventDefault();},false,true);
    click(second);
    if(!(firstItem.flags&web::Checked)||(secondItem.flags&web::Checked))return false;
    click(check);
    if(order!="CTBIH")return false;
    if(bool(doc.items[checkboxIndex].flags&web::Checked)==wasChecked)return false;
    click(check);
    if(bool(doc.items[checkboxIndex].flags&web::Checked)!=wasChecked)return false;
    click(second);
    if(!(secondItem.flags&web::Checked)||(firstItem.flags&web::Checked))return false;
    click(first);
    if(!(firstItem.flags&web::Checked)||(secondItem.flags&web::Checked))return false;
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
bool checkFormTextEditing(HWND window,web::Document& doc){
    if(!doc.layout)return false;
    const web::Box* field=nullptr;
    for(const auto& box:doc.layout->boxes)
        if(box.style->control==web::Control::Text&&!(box.style->flags&web::Password)){field=&box;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    POINT point{int(std::lround((field->x+field->width*.5f)*doc.layout->scale)),
                top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset};
    auto index=int(field->style-doc.items.data());
    auto nodeId=doc.items[index].domNodeId;
    if(formControlAt(point.x,point.y)!=index)return false;
    auto coordinates=MAKELPARAM(point.x,point.y);
    SendMessage(window,WM_LBUTTONDOWN,0,coordinates);
    SendMessage(window,WM_LBUTTONUP,0,coordinates);
    auto editor=GetFocus();
    if(!isFormEditor(editor))return false;
    SetWindowText(editor,L"typed value");
    auto changed=doc.formValues.find(nodeId);
    if(changed==doc.formValues.end()||changed->second!=L"typed value")return false;
    SetWindowText(editor,L"nanobyte");
    SetFocus(window);
    auto restored=doc.formValues.find(nodeId);
    return restored!=doc.formValues.end()&&restored->second==L"nanobyte"&&doc.layout==nullptr;
}
bool checkFormTextareaEditing(HWND window,web::Document& doc){
    if(!doc.layout)return false;
    const web::Box* field=nullptr;
    for(const auto& box:doc.layout->boxes)
        if(box.style->control==web::Control::TextArea){field=&box;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    POINT point{int(std::lround((field->x+field->width*.5f)*doc.layout->scale)),
                top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset};
    auto index=int(field->style-doc.items.data());
    auto nodeId=doc.items[index].domNodeId;
    if(formControlAt(point.x,point.y)!=index)return false;
    auto coordinates=MAKELPARAM(point.x,point.y);
    SendMessage(window,WM_LBUTTONDOWN,0,coordinates);
    SendMessage(window,WM_LBUTTONUP,0,coordinates);
    auto editor=GetFocus();
    if(!isFormEditor(editor)||
       !(GetWindowLongPtr(editor,GWL_STYLE)&ES_MULTILINE))return false;
    wchar_t initial[128]{};
    GetWindowText(editor,initial,int(std::size(initial)));
    if(std::wstring_view(initial).find(L"first line")==std::wstring_view::npos)return false;
    constexpr wchar_t edited[]=L"typed first\r\ntyped second";
    constexpr wchar_t stored[]=L"typed first\ntyped second";
    // Exercise a user edit. Multiline WM_SETTEXT skips EN_CHANGE.
    SendMessage(editor,EM_SETSEL,0,-1);
    SendMessage(editor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(edited));
    auto changed=doc.formValues.find(nodeId);
    if(changed==doc.formValues.end()||changed->second!=stored)return false;
    SetFocus(window);
    auto restored=doc.formValues.find(nodeId);
    return restored!=doc.formValues.end()&&restored->second==stored&&doc.layout==nullptr;
}
bool checkEmptyFormTextareaEditing(HWND window,web::Document& doc){
    if(!doc.layout||!std::any_of(doc.layout->lines.begin(),doc.layout->lines.end(),[](auto& line){
        return line.text==L"Empty hint";
    }))return false;
    const web::Box* field=nullptr;
    for(auto at=doc.layout->boxes.rbegin();at!=doc.layout->boxes.rend();++at)
        if(at->style->control==web::Control::TextArea){field=&*at;break;}
    if(!field)return false;
    int top=full?0:(header?px(bookmarksBar?128:96):0);
    POINT point{int(std::lround((field->x+field->width*.5f)*doc.layout->scale)),
                top+int(std::lround((field->y+field->height*.5f)*doc.layout->scale))-tabs[active].viewport.offset};
    auto index=int(field->style-doc.items.data());
    auto nodeId=doc.items[index].domNodeId;
    if(formControlAt(point.x,point.y)!=index)return false;
    auto coordinates=MAKELPARAM(point.x,point.y);
    SendMessage(window,WM_LBUTTONDOWN,0,coordinates);
    SendMessage(window,WM_LBUTTONUP,0,coordinates);
    auto editor=GetFocus();
    if(!isFormEditor(editor)||GetWindowTextLength(editor)!=0)return false;
    constexpr wchar_t edited[]=L"empty area";
    SendMessage(editor,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(edited));
    SetFocus(window);
    auto value=doc.formValues.find(nodeId);
    return value!=doc.formValues.end()&&value->second==edited&&doc.layout==nullptr;
}
bool checkFormTextareaRendered(const web::Document& doc){
    if(!doc.layout)return false;
    unsigned checked=0;
    for(const auto& item:doc.items)if(item.kind==web::Kind::Open&&item.control==web::Control::TextArea){
        auto value=doc.formValues.find(item.domNodeId);
        if(value==doc.formValues.end())return false;
        std::wstring rendered;
        for(const auto& line:doc.layout->lines)for(const auto& run:line.runs)
            if(!run.object()&&run.item->controlId==item.controlId)
                rendered.append(line.text,run.range.startPosition,run.range.length);
        if(rendered!=value->second)return false;
        ++checked;
    }
    return checked==2;
}
bool checkViewportSizing(const web::Document& doc){
    if(!web::documentGraphics().init())return false;
    auto measure=[&](float width,float height){
        web::Layout layout;
        layout.build(doc,width,height,1,nullptr);
        for(auto& box:layout.boxes)
            if(box.style->width.unit==web::SizeUnit::ViewWidth)
                return std::pair{box.width,box.height};
        return std::pair{0.f,0.f};
    };
    return measure(800,600)==std::pair{300.f,180.f}&&
           measure(400,200)==std::pair{220.f,100.f};
}
bool checkIncrementalLayout(){
    if(!web::documentGraphics().init())return false;
    auto make=[](std::wstring_view first,bool reversed,bool includeTail){
        web::Document doc;
        auto block=[&](web::Kind kind,web::DomNodeId id,web::DomNodeId parent){
            web::Item item;
            item.kind=kind;
            item.domNodeId=id;
            item.parentDomNodeId=parent;
            doc.items.push_back(item);
        };
        auto paragraph=[&](web::DomNodeId id,std::wstring_view text){
            block(web::Kind::Open,id,2);
            block(web::Kind::Text,id+1,id);
            doc.items.back().text={unsigned(doc.text.size()),unsigned(text.size())};
            doc.text+=text;
            block(web::Kind::Close,id,2);
        };
        block(web::Kind::Open,1,0);
        block(web::Kind::Open,2,1);
        paragraph(3,first);
        if(reversed&&includeTail)paragraph(7,L"Tail");
        paragraph(5,L"متن ثابت");
        if(!reversed&&includeTail)paragraph(7,L"Tail");
        block(web::Kind::Close,2,1);
        block(web::Kind::Close,1,0);
        return doc;
    };
    auto build=[](web::Document& doc,const web::Document* previous,float width=240.f,
                  const web::Layout* local=nullptr){
        doc.layout=std::make_shared<web::Layout>();
        doc.layout->build(doc,width,680,1,previous,local);
    };
    auto sameGeometry=[](const web::Layout& a,const web::Layout& b){
        auto closeEnough=[](float x,float y){return std::abs(x-y)<.01f;};
        if(!closeEnough(a.height,b.height)||a.orderedLines!=b.orderedLines||
           a.boxes.size()!=b.boxes.size()||a.lines.size()!=b.lines.size())return false;
        for(size_t i=0;i<a.boxes.size();++i){
            const auto& x=a.boxes[i];const auto& y=b.boxes[i];
            if(x.style!=y.style||!closeEnough(x.x,y.x)||!closeEnough(x.y,y.y)||
               !closeEnough(x.width,y.width)||!closeEnough(x.height,y.height)||
               a.blocks[i].parent!=b.blocks[i].parent||a.blocks[i].endBox!=b.blocks[i].endBox||
               a.blocks[i].endItem!=b.blocks[i].endItem)return false;
        }
        for(size_t i=0;i<a.lines.size();++i){
            const auto& x=a.lines[i];const auto& y=b.lines[i];
            if(x.text!=y.text||!closeEnough(x.x,y.x)||!closeEnough(x.y,y.y)||!closeEnough(x.height,y.height)||
               x.runs.size()!=y.runs.size())return false;
            for(size_t j=0;j<x.runs.size();++j)
                if(x.runs[j].item!=y.runs[j].item)return false;
        }
        return true;
    };
    auto initial=make(L"Before",false,true);
    build(initial,nullptr);
    auto changed=make(L"A different label\nwith two lines",true,true);
    build(changed,&initial);
    const auto& old=*initial.layout;
    const auto& next=*changed.layout;
    web::Layout fresh;
    fresh.build(changed,240,680,1,nullptr);
    if(!sameGeometry(next,fresh)||next.reusedBlocks!=2||next.lines.size()!=3||
       next.lines[0].layout.Get()==old.lines[0].layout.Get()||
       next.lines[2].layout.Get()!=old.lines[1].layout.Get()||next.lines[2].y<=old.lines[1].y)return false;

    auto shorter=make(L"A different label\nwith two lines",false,false);
    build(shorter,&changed);
    fresh=web::Layout{};
    fresh.build(shorter,240,680,1,nullptr);
    if(shorter.layout->reusedBlocks!=2||!sameGeometry(*shorter.layout,fresh))return false;
    build(shorter,&changed,120);
    if(shorter.layout->reusedBlocks!=0)return false;

    // Local changes retain the item buffer, but regenerate the dependent control.
    auto edited=make(L"Placeholder",false,false);
    auto& field=edited.items[3];
    field.control=web::Control::Text;
    build(edited,nullptr);
    edited.formValues[field.domNodeId]=L"Replacement that wraps onto another line";
    edited.invalidateLayout();
    auto stale=std::move(edited.staleLayout);
    build(edited,nullptr,240,stale.get());
    fresh=web::Layout{};
    fresh.build(edited,240,680,1,nullptr);
    return edited.layout->reusedBlocks==1&&sameGeometry(*edited.layout,fresh)&&
           edited.layout->lines[0].text==edited.formValues[field.domNodeId]&&
           edited.layout->lines[1].layout.Get()==stale->lines[1].layout.Get();
}

bool checkBoxAndInlineLayout(const web::Document& parsed){
    const auto styled=std::find_if(parsed.items.begin(),parsed.items.end(),[&](const web::Item& item){
        return item.kind==web::Kind::Open&&parsed.read(item.elementId)==L"left";
    });
    if(styled==parsed.items.end()||styled->padding[1]!=web::BoxLength{5.f,web::SizeUnit::Percent}||
       styled->margin[2]!=-4)return false;
    web::Layout parsedLayout;
    parsedLayout.build(parsed,400,500,1,nullptr);
    const auto box=std::find_if(parsedLayout.boxes.begin(),parsedLayout.boxes.end(),[&](const web::Box& b){
        return b.style==&*styled;
    });
    if(box==parsedLayout.boxes.end()||std::abs(box->padding[1]-19.2f)>.01f)return false;

    web::Document doc;
    web::Item first,second,third,close,text,image;
    first.kind=second.kind=third.kind=web::Kind::Open;
    close.kind=web::Kind::Close;
    first.height=second.height=20;
    first.margin[2]=24;
    second.margin[0]=16;
    second.margin[2]=-8;
    third.margin[0]=12;
    third.flags=web::BorderBox|web::AutoLeft|web::AutoRight;
    third.width=200;
    third.padding[3]=third.padding[1]={10.f,web::SizeUnit::Percent};
    third.border=2;
    doc.text=L"سلام\nHello";
    text.text={0,unsigned(doc.text.size())};
    text.flags=web::Rtl;
    text.lineHeightKind=web::LineHeightKind::Length;
    text.lineHeight=20;
    image.kind=web::Kind::Image;
    image.width=80;
    image.maxHeight=30;
    image.margin[0]=4;
    image.margin[2]=6;
    image.inlineAlign=web::InlineAlign::Offset;
    image.inlineOffset=10;
    doc.items={first,close,second,close,third,text,image,close};
    web::Layout layout;
    layout.build(doc,400,500,1,nullptr);
    if(layout.boxes.size()!=3||layout.lines.size()!=1)return false;
    if(layout.boxes[1].y!=44||layout.boxes[2].y!=68||layout.boxes[2].x!=100||
       layout.boxes[2].width!=200||layout.boxes[2].padding[1]!=40)return false;
    const auto& line=layout.lines.front();
    if(line.lineBoxes.size()<2||line.runs.size()!=2)return false;
    const auto& run=line.runs.back();
    const auto& row=line.lineBoxes.back();
    return run.imageWidth==80&&run.imageHeight==30&&run.baseline==50&&
        row.range.startPosition<=run.range.startPosition&&
        row.baseline+.01f>=run.baseline&&row.height+.01f>=row.baseline;
}

bool checkFlexLayout(const web::Document& doc){
    auto closeEnough=[](float a,float b){return std::abs(a-b)<.05f;};
    web::FlexLayout solver;
    solver.mainSize=160;
    solver.mainGap=10;
    solver.slots.resize(2);
    solver.slots[0].base=100;solver.slots[0].minimum=90;
    solver.slots[1].base=100;
    solver.resolveMain();
    if(!closeEnough(solver.slots[0].main,90)||!closeEnough(solver.slots[1].main,60))return false;

    solver.mainSize=200;
    solver.mainGap=0;
    solver.slots[0].base=40;solver.slots[0].minimum=0;
    solver.slots[1].base=40;
    solver.slots[1].mainMargin.autoBefore=true;
    solver.resolveMain();
    if(!closeEnough(solver.slots[1].mainPosition,160))return false;
    solver.reverseMain=true;
    solver.resolveMain();
    if(!closeEnough(solver.slots[0].mainPosition,160)||!closeEnough(solver.slots[1].mainPosition,0))return false;

    web::Layout view;
    view.build(doc,640,800,1,nullptr);
    auto find=[&](std::wstring_view id)->const web::Box*{
        for(const auto& box:view.boxes)if(doc.read(box.style->elementId)==id)return &box;
        return nullptr;
    };
    auto row=find(L"row"),a=find(L"a"),b=find(L"b");
    if(!row||!a||!b||!row->style->flex.container||
       !closeEnough(b->x-row->x,0)||!closeEnough(b->width,180)||
       !closeEnough(a->x-row->x,200)||!closeEnough(a->width,100)||
       !closeEnough(a->y-row->y,30)||!closeEnough(b->y-row->y,25))return false;
    const auto first=std::find(view.boxPaintOrder.begin(),view.boxPaintOrder.end(),size_t(b-view.boxes.data()));
    const auto second=std::find(view.boxPaintOrder.begin(),view.boxPaintOrder.end(),size_t(a-view.boxes.data()));
    if(first==view.boxPaintOrder.end()||second==view.boxPaintOrder.end()||first>=second)return false;

    auto wrap=find(L"wrap"),w1=find(L"w1"),w2=find(L"w2"),w3=find(L"w3");
    if(!wrap||!w1||!w2||!w3||!closeEnough(w1->y,wrap->y)||!closeEnough(w2->y,w1->y)||
       !closeEnough(w2->x-w1->x,80)||!closeEnough(w3->x,w1->x)||!closeEnough(w3->y-wrap->y,100))return false;

    auto column=find(L"column"),c1=find(L"c1"),c2=find(L"c2");
    if(!column||!c1||!c2||!closeEnough(c1->x-column->x,80)||!closeEnough(c2->x,c1->x)||
       !closeEnough(c1->y-column->y,90)||!closeEnough(c2->y-column->y,50))return false;

    auto paragraph=find(L"paragraph"),inlined=find(L"inline"),i1=find(L"i1"),i2=find(L"i2");
    if(!paragraph||!inlined||!i1||!i2||!inlined->style->flex.inlineContainer||
       !closeEnough(inlined->width,65)||inlined->x<=paragraph->x||!closeEnough(i1->x,inlined->x)||
       !closeEnough(i2->x-i1->x,35))return false;
    bool inlineObject=false;
    for(const auto& line:view.lines)for(const auto& run:line.runs)if(run.inlineEndBox&&run.item==inlined->style){
        auto bounds=line.objectBounds(run);
        inlineObject=bounds&&closeEnough(bounds->left,inlined->x)&&closeEnough(bounds->top,inlined->y);
    }
    auto anon=find(L"anonymous"),fixed=find(L"fixed");
    return inlineObject&&anon&&fixed&&fixed->x>anon->x&&closeEnough(fixed->width,40);
}

bool checkPositionLayout(const web::Document& doc){
    auto closeEnough=[](float a,float b){return std::abs(a-b)<.05f;};
    web::Layout view;
    view.build(doc,640,500,1,nullptr);
    auto find=[&](std::wstring_view id)->const web::Box*{
        for(const auto& box:view.boxes)if(doc.read(box.style->elementId)==id)return &box;
        return nullptr;
    };
    auto stage=find(L"stage"),relative=find(L"relative"),absolute=find(L"absolute"),after=find(L"after");
    if(!stage||!relative||!absolute||!after||
       !closeEnough(relative->x-stage->x,30)||!closeEnough(relative->y-stage->y,17)||
       !closeEnough(absolute->x-stage->x,14)||!closeEnough(absolute->y-stage->y,10)||
       !closeEnough(absolute->width,252)||!closeEnough(after->y-stage->y,42))return false;
    auto cover=find(L"cover"),negative=find(L"negative");
    if(!cover||!negative)return false;
    const auto hit=view.topHit(doc,cover->x+cover->width-2,cover->y+cover->height-2);
    if(hit!=cover->style)return false;
    size_t parentPass=view.paintPasses.size(),negativePass=parentPass;
    for(size_t i=0;i<view.paintPasses.size();++i){
        for(auto index:view.paintPasses[i].boxes){
            if(&view.boxes[index]==stage)parentPass=i;
            if(&view.boxes[index]==negative)negativePass=i;
        }
    }
    if(parentPass>=negativePass||negativePass==view.paintPasses.size())return false;

    auto sticky=find(L"sticky"),area=find(L"sticky-area"),fixed=find(L"fixed"),escaped=find(L"fixed-in-clip");
    if(!sticky||!area||!fixed||!escaped||!view.hasScrollPositioning()||
       !closeEnough(sticky->y-area->y,40)||!closeEnough(fixed->x,588)||!closeEnough(fixed->y,452)||
       !view.pointVisible(doc,escaped->style->domNodeId,escaped->x+1,escaped->y+1,false))return false;
    const float originalHeight=view.height;
    const float offset=area->y+60;
    view.syncPosition(offset);
    if(!closeEnough(sticky->y,offset+12)||!closeEnough(fixed->y,offset+452)||view.height!=originalHeight)return false;
    view.syncPosition(area->y+300);
    if(!closeEnough(sticky->y+sticky->height,area->y+area->height))return false;
    view.syncPosition(0);
    if(!closeEnough(sticky->y-area->y,40)||!closeEnough(fixed->y,452))return false;
    const auto inlineBox=find(L"inline-relative");
    if(!inlineBox||inlineBox->width<=0||inlineBox->width>110)return false;
    for(const auto& line:view.lines)for(const auto& run:line.runs)if(run.inlineEndBox&&run.item==inlineBox->style){
        const auto origin=line.objectBounds(run);
        return origin&&closeEnough(inlineBox->x-origin->left,5)&&closeEnough(inlineBox->y-origin->top,-4);
    }
    return false;
}

bool checkResponsiveLayout(const web::Document& doc,bool narrow){
    using namespace web;
    auto approx=[](float a,float b){return std::abs(a-b)<.05f;};
    using markup::BackgroundAxis;
    auto x=markup::backgroundPosition("right 25%",BackgroundAxis::X);
    auto y=markup::backgroundPosition("bottom 12px",BackgroundAxis::Y);
    auto centered=markup::backgroundPosition("center bottom 25%");
    if(!x||x->x!=.75f||x->fromRight||!y||!y->fromBottom||y->offsetY!=12||
       !centered||centered->x!=.5f||centered->y!=.75f||
       markup::backgroundPosition("top",BackgroundAxis::X)||
       markup::backgroundPosition("left 10px",BackgroundAxis::Y)||
       markup::backgroundPosition("right center",BackgroundAxis::X))return false;
    auto expression=markup::boxLength("calc((50% - 10px) * 2 / 2 + 5vw)",16);
    if(!expression||expression->unit!=SizeUnit::Calculated||expression->value!=-10||
       expression->percent!=50||expression->vw!=5||markup::boxLength("calc(10px * 2px)",16)||
       markup::boxLength("calc(10px / 0)",16))return false;
    const markup::MediaViewport viewport{540,800,2};
    if(!markup::matchesMedia("screen and (400px <= width < 620px) and (orientation: portrait)",viewport)||
       !markup::matchesMedia("(min-resolution: 192dpi) and (max-aspect-ratio: 1/1)",viewport)||
       markup::matchesMedia("print, (height < 600px)",viewport)||
       markup::matchesMedia("not screen and (width > 600px)",{800,600,1}))return false;

    if(!markup::matchesMedia("(hover) and (pointer:fine) and (scripting:none)",viewport)||
       !markup::matchesMedia("(resolution:2x) and (prefers-color-scheme:light)",viewport)||
       !markup::matchesMedia("(unknown-feature:yes) or (any-hover:hover)",viewport)||
       markup::matchesMedia("(scripting) or (pointer:coarse) or (prefers-reduced-motion)",viewport)||
       markup::matchesMedia("(any-pointer:none) or (display-mode:standalone)",viewport))return false;

    GridLayout dense;
    dense.columns.explicitCount=3;dense.dense=true;
    dense.slots.resize(3);
    dense.slots[0].column=1;dense.slots[0].row=0;
    dense.slots[1].columns=2;
    dense.place();
    if(dense.slots[1].row!=1||dense.slots[2].row!=0||dense.slots[2].column!=0)return false;

    Layout layout;
    const float width=narrow?540.f:800.f,height=narrow?800.f:600.f;
    layout.build(doc,width,height,1,nullptr);
    auto find=[&](std::wstring_view id)->const Box*{
        for(const auto& box:layout.boxes)if(doc.read(box.style->elementId)==id)return &box;
        return nullptr;
    };
    auto grid=find(L"responsive"),side=find(L"side"),main=find(L"main"),foot=find(L"foot");
    if(!grid||!side||!main||!foot||!grid->style->grid.container)return false;
    const float gridWidth=narrow?500.f:320.f;
    if(!approx(grid->width,gridWidth)||!approx(side->x,grid->x)||
       !approx(side->width,narrow?gridWidth:100)||!approx(main->x-grid->x,narrow?0:120)||
       !approx(main->y-grid->y,narrow?46:0)||!approx(foot->y-grid->y,narrow?92:50)||
       !approx(foot->width,gridWidth)||!approx(grid->height,narrow?128:100))return false;
    auto calc=find(L"calc"),fit=find(L"fit"),fitA=find(L"fit-a"),fitB=find(L"fit-b");
    if(!calc||!fit||!fitA||!fitB||!approx(calc->width,narrow?277:422)||
       !approx(calc->height,narrow?92:65)||!approx(calc->padding[0],narrow?7:0)||!approx(calc->margin[3],narrow?9:0)||
       calc->style->color!=(narrow?0xffc02020:0xff204080)||
       !approx(fitA->width,155)||!approx(fitB->x-fit->x,165))return false;
    auto inlined=find(L"inline-grid");
    return inlined&&inlined->style->grid.inlineContainer&&approx(inlined->width,60);
}

bool checkLayoutCore(const web::Document& doc){
    web::Layout layout;
    layout.build(doc,800,600,1,nullptr);
    auto find=[&](std::wstring_view id)->const web::Box*{
        for(const auto& box:layout.boxes)if(doc.read(box.style->elementId)==id)return &box;
        return nullptr;
    };
    auto atomic=find(L"atomic"),minimum=find(L"minimum"),maximum=find(L"maximum"),fit=find(L"fit");
    auto scroll=find(L"scroll"),inner=find(L"inner");
    if(!atomic||!minimum||!maximum||!fit||!scroll||!inner||atomic->width!=90||atomic->height!=28||
       atomic->x<=8||minimum->width>=fit->width||fit->width!=100||maximum->width<=fit->width)return false;
    const auto index=size_t(atomic-layout.boxes.data());
    if(!layout.blocks[index].identity)return false;
    web::Layout resized;
    resized.build(doc,700,600,1,nullptr);
    if(resized.blocks[index].identity!=layout.blocks[index].identity)return false;
    const float top=inner->y,frameTop=scroll->y;
    if(layout.scrollContainerAt(doc,scroll->x+5,scroll->y+5,50,false)!=web::Layout::WheelResult::Scrolled||
       inner->y!=top-50||scroll->y!=frameTop)return false;
    resized.inheritScroll(layout);
    return resized.boxes[size_t(inner-layout.boxes.data())].y==top-50;
}
