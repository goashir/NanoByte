#include "document_forms.h"
#include "../engine/html_input.h"
#include "document_layout.h"
#include "../engine/network.h"

namespace web {
namespace {
HWND formEditor=nullptr;
int formEditorItem=-1;
Identity formEditorTab=0;
DomNodeId formEditorNode=0;
std::weak_ptr<net::Page> formEditorPage;
bool syncingFormEditor=false,dirtyFormEditor=false;

Document* editingDocument(){
    auto tab=std::find_if(tabs.begin(),tabs.end(),[](const auto& candidate){return candidate.uid==formEditorTab;});
    if(tab==tabs.end()||!tab->response||!tab->response->document||tab->response!=formEditorPage.lock())return nullptr;
    auto* doc=tab->response->document.get();
    auto matches=[&](unsigned index){
        if(index>=doc->items.size())return false;
        const auto& item=doc->items[index];
        return item.domNodeId==formEditorNode&&item.kind==Kind::Open&&
               (item.control==Control::Text||item.control==Control::TextArea);
    };
    if(matches(doc->focusedControl))formEditorItem=int(doc->focusedControl);
    else if(!matches(unsigned(formEditorItem)))return nullptr;
    return doc;
}
void finishFormEditor(HWND window,bool reflow=true){
    auto doc=editingDocument();
    if(doc&&dirtyFormEditor&&reflow){
        doc->invalidateLayout();
        if(formEditorTab==tabs[active].uid)InvalidateRect(window,nullptr,FALSE);
    }
    dirtyFormEditor=false;
    formEditorItem=-1;
    formEditorTab=0;
    formEditorNode=0;
    formEditorPage.reset();
    if(formEditor&&IsWindow(formEditor))ShowWindow(formEditor,SW_HIDE);
}
LRESULT CALLBACK formEditProc(HWND child,UINT message,WPARAM wParam,LPARAM lParam,UINT_PTR,DWORD_PTR){
    auto style=GetWindowLongPtr(child,GWL_STYLE);
    if((message==WM_MOUSEWHEEL||message==WM_MOUSEHWHEEL)&&!(style&ES_MULTILINE))
        return SendMessage(GetParent(child),message,wParam,lParam);
    if(message==WM_KEYDOWN&&wParam==VK_ESCAPE){
        SetFocus(GetParent(child));
        return 0;
    }
    if(message==WM_KEYDOWN&&wParam==VK_RETURN&&!(style&ES_MULTILINE)){
        auto window=GetParent(child);
        if(auto doc=editingDocument();doc&&formEditorTab==tabs[active].uid)
            forms::submitFormOnEnter(window,*doc,formEditorItem);
        return 0;
    }
    if(message==WM_MOUSEMOVE&&full)cancelHide(GetParent(child));
    return DefSubclassProc(child,message,wParam,lParam);
}

void positionFormEditor(const Tab& tab,const Layout& layout){
    if(!formEditor||formEditorTab!=tab.uid||!tab.response)return;
    if(editingDocument()!=tab.response->document.get()||formEditorItem<0){
        finishFormEditor(GetParent(formEditor));
        return;
    }
    auto& doc=*tab.response->document;
    if(size_t(formEditorItem)>=doc.items.size())return;
    const Box* target=nullptr;
    for(const auto& box:layout.boxes)if(box.style==&doc.items[formEditorItem]){target=&box;break;}
    if(!target){finishFormEditor(GetParent(formEditor),false);return;}
    int start=full?0:(header?px(bookmarksBar?128:96):0);
    int x=int(std::lround(target->x*layout.scale));
    int y=start+int(std::lround(target->y*layout.scale))-tab.viewport.offset;
    int w=std::max(1,int(std::lround(target->width*layout.scale)));
    int h=std::max(1,int(std::lround(target->height*layout.scale)));
    SetWindowPos(formEditor,HWND_TOP,x,y,w,h,SWP_NOACTIVATE);
    if(auto clip=layout.clipBounds(doc,target->style->domNodeId,false)){
        int left=std::clamp(int(std::floor(clip->left*layout.scale))-x,0,w);
        int topEdge=std::clamp(start+int(std::floor(clip->top*layout.scale))-tab.viewport.offset-y,0,h);
        int right=std::clamp(int(std::ceil(clip->right*layout.scale))-x,0,w);
        int bottom=std::clamp(start+int(std::ceil(clip->bottom*layout.scale))-tab.viewport.offset-y,0,h);
        HRGN region=CreateRectRgn(left,topEdge,std::max(left,right),std::max(topEdge,bottom));
        if(region&&!SetWindowRgn(formEditor,region,TRUE))DeleteObject(region);
    }else SetWindowRgn(formEditor,nullptr,TRUE);
}
} // namespace

} // namespace web

void forms::syncEditor(HWND window,const Tab& tab,const web::Layout& layout){
    if(web::formEditor&&web::formEditorTab!=tab.uid)hideFormEditor(window);
    web::positionFormEditor(tab,layout);
}

bool forms::resumeEditor(HWND window,web::Document& doc,int index){
    if(!web::formEditor||web::editingDocument()!=&doc||web::formEditorItem!=index||
       !IsWindowVisible(web::formEditor))return false;
    SetFocus(web::formEditor);
    InvalidateRect(window,nullptr,FALSE);
    return true;
}

namespace {
bool stepNumberInput(HWND window,web::Document& doc,unsigned index,int direction){
    if(index>=doc.items.size()||!direction)return false;
    auto& field=doc.items[index];
    if(field.control!=web::Control::Text||field.textType!=web::TextType::Number||
       (field.flags&(web::Disabled|web::ReadOnly)))return true;
    auto& tab=tabs[active];
    if(!web::formEditor||GetFocus()!=web::formEditor||web::formEditorTab!=tab.uid||
       web::formEditorItem!=int(index))return false;
    auto next=forms::steppedValue(doc,index,direction);
    if(!next)return true;
    const auto& text=*next;
    doc.formValues[field.domNodeId]=text;
    web::dirtyFormEditor=true;
    web::syncingFormEditor=true;
    SetWindowTextW(web::formEditor,text.c_str());
    SendMessageW(web::formEditor,EM_SETSEL,text.size(),text.size());
    web::syncingFormEditor=false;
    InvalidateRect(window,nullptr,FALSE);
    return true;
}
} // namespace

bool forms::handleTextKey(HWND window,web::Document& doc,WPARAM key){
    if(doc.focusedControl>=doc.items.size())return false;
    const auto& item=doc.items[doc.focusedControl];
    if(item.textType==web::TextType::Search&&key==VK_ESCAPE&&
       web::formEditor&&GetFocus()==web::formEditor&&web::formEditorTab==tabs[active].uid&&
       web::formEditorItem==int(doc.focusedControl)){
        if(GetWindowTextLengthW(web::formEditor)>0){
            doc.formValues[item.domNodeId]=L"";
            web::dirtyFormEditor=true;
            web::syncingFormEditor=true;
            SetWindowTextW(web::formEditor,L"");
            web::syncingFormEditor=false;
            InvalidateRect(window,nullptr,FALSE);
        }
        return true;
    }
    if(key==VK_RETURN)
        return submitFormOnEnter(window,doc,int(doc.focusedControl));
    if(item.textType==web::TextType::Number&&
       (key==VK_UP||key==VK_DOWN))
        return stepNumberInput(window,doc,doc.focusedControl,key==VK_UP?1:-1);
    return false;
}

bool openFormEditor(HWND window,int index){
    auto& tab=tabs[active];
    if(!tab.response)return false;
    auto doc=tab.response->document;
    if(!doc||!doc->layout||index<0||size_t(index)>=doc->items.size())return false;
    auto& item=doc->items[index];
    if(item.kind!=web::Kind::Open||(item.flags&(web::Disabled|web::ReadOnly))||
       (item.control!=web::Control::Text&&item.control!=web::Control::TextArea))return false;
    if(web::formEditor&&web::editingDocument()==doc.get()&&web::formEditorItem==index){SetFocus(web::formEditor);return true;}
    if(web::formEditor&&GetFocus()==web::formEditor)SetFocus(window);
    if(!doc->layout)return false;
    const bool multiline=item.control==web::Control::TextArea;
    const bool noWrap=item.whiteSpace==web::WhiteSpaceMode::Pre||item.whiteSpace==web::WhiteSpaceMode::NoWrap;
    const DWORD style=multiline?ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL|
                                (noWrap?ES_AUTOHSCROLL|WS_HSCROLL:0):
                                ES_AUTOHSCROLL|((item.flags&web::Password)?ES_PASSWORD:0);
    if(web::formEditor&&((GetWindowLongPtr(web::formEditor,GWL_STYLE)^style)&(ES_MULTILINE|ES_PASSWORD|ES_AUTOHSCROLL))){
        DestroyWindow(web::formEditor);
        web::formEditor=nullptr;
    }
    if(!web::formEditor){
        web::formEditor=CreateWindowEx(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_TABSTOP|style,
                                  0,0,1,1,window,nullptr,GetModuleHandle(nullptr),nullptr);
        if(!web::formEditor)return false;
        SetWindowSubclass(web::formEditor,web::formEditProc,2,0);
        SendMessage(web::formEditor,WM_SETFONT,(WPARAM)ui,TRUE);
        if(style&ES_PASSWORD)SendMessage(web::formEditor,EM_SETPASSWORDCHAR,0x25cf,0);
    }
    web::formEditorItem=index;
    web::formEditorTab=tab.uid;
    web::formEditorNode=item.domNodeId;
    web::formEditorPage=tab.response;
    web::dirtyFormEditor=false;
    auto value=forms::formFieldValue(*doc,item,index);
    if(multiline)value=forms::normalizeFormText(value);
    SendMessage(web::formEditor,EM_SETLIMITTEXT,std::max(1u,std::min(item.maxLength,4096u)*(multiline?2u:1u)),0);
    web::syncingFormEditor=true;
    SetWindowText(web::formEditor,value.c_str());
    web::syncingFormEditor=false;
    web::positionFormEditor(tab,*doc->layout);
    if(web::formEditorItem!=index)return false;
    ShowWindow(web::formEditor,SW_SHOW);
    SetFocus(web::formEditor);
    SendMessage(web::formEditor,EM_SETSEL,value.size(),value.size());
    return true;
}
bool handleFormEditorCommand(HWND window,WPARAM wParam,LPARAM lParam){
    if(!web::formEditor||reinterpret_cast<HWND>(lParam)!=web::formEditor)return false;
    auto notification=HIWORD(wParam);
    if(notification==EN_CHANGE&&!web::syncingFormEditor){
        auto doc=web::editingDocument();
        if(doc&&web::formEditorItem>=0&&size_t(web::formEditorItem)<doc->items.size()){
            const auto& field=doc->items[web::formEditorItem];
            auto nodeId=field.domNodeId;
            auto actualLength=std::max(0,GetWindowTextLength(web::formEditor));
            const bool multiline=field.control==web::Control::TextArea;
            const auto limit=std::min(field.maxLength,4096u);
            auto length=std::min(actualLength,int(limit)*(multiline?2:1));
            std::wstring value(size_t(length)+1,L'\0');
            GetWindowText(web::formEditor,value.data(),length+1);
            value.resize(length);
            DWORD caret=DWORD(length);
            if(multiline){
                SendMessage(web::formEditor,EM_GETSEL,0,reinterpret_cast<LPARAM>(&caret));
                caret=std::min(caret,DWORD(length));
                for(size_t i=caret;i>1;--i)
                    if(value[i-1]==L'\n'&&value[i-2]==L'\r')--caret;
                web::normalizeTextarea(value);
            }
            if(actualLength>length||value.size()>limit){
                // Discard excess inserted text before the caret, keeping the suffix.
                const size_t excess=value.size()>limit?value.size()-limit:0;
                size_t start=caret>excess?caret-excess:0;
                size_t end=start+excess;
                if(start&&IS_HIGH_SURROGATE(value[start-1]))--start;
                if(end<value.size()&&IS_LOW_SURROGATE(value[end]))++end;
                value.erase(start,end-start);
                auto native=multiline?forms::normalizeFormText(value):value;
                const auto position=start+std::count(value.begin(),value.begin()+start,L'\n');
                web::syncingFormEditor=true;
                SetWindowText(web::formEditor,native.c_str());
                SendMessage(web::formEditor,EM_SETSEL,position,position);
                web::syncingFormEditor=false;
            }
            // Leave the active native edit buffer alone so the caret stays put.
            if(field.control==web::Control::Text)
                web::sanitizeSingleLine(value,field.textType,field.flags&web::Multiple);
            auto existing=doc->formValues.find(nodeId);
            if(existing==doc->formValues.end()||existing->second!=value){
                doc->formValues[nodeId]=std::move(value);
                web::dirtyFormEditor=true;
                doc->pendingFormReflow=true;
            }
        }
        return true;
    }
    if(notification==EN_KILLFOCUS){web::finishFormEditor(window);return true;}
    return false;
}
bool isFormEditor(HWND window){return web::formEditor&&window==web::formEditor;}
void hideFormEditor(HWND window){
    if(!web::formEditor||!IsWindowVisible(web::formEditor))return;
    if(GetFocus()==web::formEditor)SetFocus(window);
    else web::finishFormEditor(window);
}
