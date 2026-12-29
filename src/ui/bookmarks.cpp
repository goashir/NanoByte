#include "controls.h"
#include "../navigation.h"
#include <iomanip>
#include <codecvt>

namespace {
enum Kind { Bookmark,Folder,Separator };
struct Node {
    int id=0,parent=0,kind=Bookmark;
    std::wstring name,url;
};
std::vector<Node> normal,incognito;
auto& nodes(){return tabs[active].privateMode?incognito:normal;}
auto path(){return markFile().parent_path()/L"bookmarks.tree";}
Node* findNode(int id){
    for(auto& n:nodes()) if(n.id==id) return &n;
    return nullptr;
}
int nextID(){
    int id=1;
    for(auto& n:nodes()) id=std::max(id,n.id+1);
    return id;
}
bool inside(int id,int ancestor){
    for(size_t i=0;i<=nodes().size();i++){
        if(id==ancestor) return true;
        auto n=findNode(id);
        if(!n) return false;
        id=n->parent;
    }
    return true;
}
void sync(){
    std::set<std::wstring> found;
    std::erase_if(nodes(),[&](auto& n){
        if(n.kind!=Bookmark) return false;
        if(!marks().contains(n.url)) return true;
        found.insert(n.url);
        return false;
    });
    int id=nextID();
    for(auto& url:marks()) if(!found.contains(url)){
        auto site=findSite(url);
        nodes().push_back({id++,0,Bookmark,site?site->title:host(url),url});
    }
}
void save(HWND w){
    saveMarks(w);
    if(!tabs[active].privateMode){
        auto temp=path();temp+=L"."+std::to_wstring(browser().uid)+L".tmp";
        std::wofstream file(temp,std::ios::binary);
        file.imbue(std::locale(std::locale::classic(),new std::codecvt_utf8_utf16<wchar_t>));
        for(auto& n:nodes()) file<<n.id<<' '<<n.parent<<' '<<n.kind<<' '<<std::quoted(n.name)<<' '<<std::quoted(n.url)<<'\n';
        file.close();
        if(!file||!MoveFileExW(temp.c_str(),path().c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
            DeleteFile(temp.c_str());
            MessageBox(w,L"Could not save bookmark folders.",L"Bookmarks",MB_OK);
        }
    }
    refresh(w);InvalidateRect(w,nullptr,FALSE);
}
INT_PTR CALLBACK editor(HWND dlg,UINT msg,WPARAM wp,LPARAM lp){
    auto n=(Node*)GetWindowLongPtr(dlg,GWLP_USERDATA);
    if(msg==WM_INITDIALOG){
        SetWindowLongPtr(dlg,GWLP_USERDATA,lp);
        n=(Node*)lp;
        SetDlgItemText(dlg,111,n->name.c_str());
        SetDlgItemText(dlg,112,n->url.c_str());
        HWND combo=GetDlgItem(dlg,113);
        auto add=[&](int id,const std::wstring& name){
            auto i=SendMessage(combo,CB_ADDSTRING,0,(LPARAM)name.c_str());
            SendMessage(combo,CB_SETITEMDATA,i,id);
            if(id==n->parent) SendMessage(combo,CB_SETCURSEL,i,0);
        };
        add(0,L"Bookmarks");
        for(auto& folder:nodes()) if(folder.kind==Folder){
            std::wstring label=folder.name;
            auto p=findNode(folder.parent);
            for(size_t i=0;p&&i<nodes().size();++i){label=p->name+L" / "+label;p=findNode(p->parent);}
            add(folder.id,label);
        }
        return TRUE;
    }
    if(msg!=WM_COMMAND||!n) return FALSE;
    if(LOWORD(wp)==IDCANCEL){EndDialog(dlg,0);return TRUE;}
    if(LOWORD(wp)!=IDOK) return FALSE;
    wchar_t url[32768]{},title[1024]{};
    GetDlgItemText(dlg,111,title,1024);GetDlgItemText(dlg,112,url,32768);
    if(!*url||(marks().contains(url)&&n->url!=url)){
        MessageBox(dlg,L"Enter a unique address.",L"Bookmark",MB_OK);return TRUE;
    }
    n->url=url;n->name=*title?title:url;
    auto i=SendDlgItemMessage(dlg,113,CB_GETCURSEL,0,0);
    n->parent=int(SendDlgItemMessage(dlg,113,CB_GETITEMDATA,i,0));
    EndDialog(dlg,1);return TRUE;
}
bool editNode(HWND w,Node n){
    auto old=findNode(n.id);
    std::wstring original=old?old->url:L"";
    if(n.kind==Folder){
        Prompt p{L"Folder name",n.name};
        if(!prompt(w,p)) return false;
        n.name=p.value;
    }else if(n.kind==Bookmark){
        if(DialogBoxParam(GetModuleHandle(nullptr),MAKEINTRESOURCE(110),w,editor,(LPARAM)&n)!=1) return false;
        marks().erase(original);marks().insert(n.url);
    }
    if(auto item=findNode(n.id)) *item=n;
    else nodes().push_back(n);
    return true;
}
int idOf(HWND tree,HTREEITEM item){
    TVITEM t{};t.mask=TVIF_PARAM;t.hItem=item;
    return item&&TreeView_GetItem(tree,&t)?int(t.lParam):0;
}
void populate(HWND tree,int select){
    TreeView_DeleteAllItems(tree);
    auto insert=[&](HTREEITEM parent,int id,std::wstring name){
        TVINSERTSTRUCT data{};
        data.hParent=parent;data.hInsertAfter=TVI_LAST;
        data.item.mask=TVIF_TEXT|TVIF_PARAM;
        data.item.pszText=name.data();data.item.lParam=id;
        auto item=TreeView_InsertItem(tree,&data);
        if(id==select) TreeView_SelectItem(tree,item);
        return item;
    };
    auto root=insert(TVI_ROOT,0,L"Bookmarks");
    auto walk=[&](auto&& self,int parent,HTREEITEM row,int depth)->void{
        if(depth>128) return;
        for(auto& n:nodes()) if(n.parent==parent){
            auto item=insert(row,n.id,n.kind==Separator?L"────────────────────":n.kind==Folder?L"▸  "+n.name:n.name+L"    "+n.url);
            if(n.kind==Folder) self(self,n.id,item,depth+1);
        }
        TreeView_Expand(tree,row,TVE_EXPAND);
    };
    walk(walk,0,root,0);
    TreeView_EnsureVisible(tree,TreeView_GetSelection(tree));
}
struct Manager {int drag=0;std::vector<std::wstring> open;};
INT_PTR CALLBACK manager(HWND dlg,UINT msg,WPARAM wp,LPARAM lp){
    HWND tree=GetDlgItem(dlg,121);
    if(msg==WM_INITDIALOG){
        SetWindowLongPtr(dlg,GWLP_USERDATA,lp);
        TreeView_SetBkColor(tree,appearance::color(RGB(37,32,52)));TreeView_SetTextColor(tree,appearance::color(RGB(235,228,255)));
        TreeView_SetItemHeight(tree,px(25));
        populate(tree,0);return TRUE;
    }
    auto state=(Manager*)GetWindowLongPtr(dlg,GWLP_USERDATA);
    if(!state||!tree) return FALSE;
    int selected=idOf(tree,TreeView_GetSelection(tree));
    auto node=findNode(selected);
    int folder=node?(node->kind==Folder?node->id:node->parent):0;
    int cmd=LOWORD(wp);
    if(msg==WM_NOTIFY){
        auto nm=(NMHDR*)lp;
        if(nm->code==TVN_BEGINDRAG){
            state->drag=int(((NMTREEVIEW*)lp)->itemNew.lParam);
            if(state->drag) SetCapture(dlg);
            return TRUE;
        }
        if(nm->code!=NM_DBLCLK||!node||node->kind!=Bookmark) return FALSE;
        cmd=127;
    }else if(msg==WM_CAPTURECHANGED){
        state->drag=0;TreeView_SelectDropTarget(tree,nullptr);return FALSE;
    }else if((msg==WM_MOUSEMOVE||msg==WM_LBUTTONUP)&&state->drag){
        TVHITTESTINFO hit{};
        GetCursorPos(&hit.pt);ScreenToClient(tree,&hit.pt);
        auto row=TreeView_HitTest(tree,&hit);
        TreeView_SelectDropTarget(tree,row);
        if(msg==WM_MOUSEMOVE) return TRUE;
        int from=state->drag,to=idOf(tree,row);
        ReleaseCapture();
        if(!row||inside(to,from)||!findNode(from)) return TRUE;
        Node copy=*findNode(from);
        auto target=findNode(to);
        bool before=target&&target->kind!=Folder;
        copy.parent=before?target->parent:to;
        std::erase_if(nodes(),[&](auto& n){return n.id==from;});
        auto pos=std::find_if(nodes().begin(),nodes().end(),[&](auto& n){return before&&n.id==to;});
        nodes().insert(pos,copy);populate(tree,from);return TRUE;
    }else if(msg!=WM_COMMAND) return FALSE;
    if(cmd==IDCANCEL){EndDialog(dlg,0);return TRUE;}
    if(cmd==127){
        for(auto& n:nodes()) if(n.kind==Bookmark&&inside(n.id,selected)) state->open.push_back(n.url);
        if(!state->open.empty()) EndDialog(dlg,1);
        return TRUE;
    }
    if(cmd==126&&node){
        if(node->kind==Folder&&MessageBox(dlg,L"Remove this folder and its contents?",L"Bookmarks",MB_YESNO|MB_DEFBUTTON2)!=IDYES) return TRUE;
        std::set<int> remove;
        for(auto& n:nodes()) if(inside(n.id,selected)){remove.insert(n.id);marks().erase(n.url);}
        std::erase_if(nodes(),[&](auto& n){return remove.contains(n.id);});
        selected=0;
    }else if(cmd==125&&node) editNode(dlg,*node);
    else if(cmd>=122&&cmd<=124){
        Node n{nextID(),folder,cmd==122?Folder:cmd==123?Bookmark:Separator,L"",L""};
        if(editNode(dlg,n)) selected=n.id;
    }else return FALSE;
    populate(tree,selected);return TRUE;
}
}
void readTree(){
    normal.clear();
    std::wifstream file(path(),std::ios::binary);
    file.imbue(std::locale(std::locale::classic(),new std::codecvt_utf8_utf16<wchar_t>));
    Node n;
    while(file>>n.id>>n.parent>>n.kind>>std::quoted(n.name)>>std::quoted(n.url))
        if(n.id>0&&n.id<1000000000) normal.push_back(n);
}
void clearPrivateTree(){incognito.clear();}
std::wstring savedTitle(const std::wstring& url){
    for(auto& n:nodes()) if(n.url==url) return n.name;
    auto site=findSite(url);
    return site?site->title:host(url);
}
void bookmarkEditor(HWND w){
    sync();
    auto url=markAddress();
    Node item{nextID(),0,Bookmark,savedTitle(url),url};
    for(auto& n:nodes()) if(n.url==url) item=n;
    if(editNode(w,item)) save(w);
}
void bookmarkTree(HWND w){
    sync();
    Manager managerState;
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_TREEVIEW_CLASSES};
    InitCommonControlsEx(&init);
    DialogBoxParam(GetModuleHandle(nullptr),MAKEINTRESOURCE(120),w,manager,(LPARAM)&managerState);
    save(w);
    bool priv=tabs[active].privateMode;
    for(auto& url:managerState.open){newTab(w,false,priv);navigate(w,url);}
}
#ifdef BROWSER_SMOKE_TEST
bool treeCheck(HWND w){
    if(nodes().empty()){
        nodes()={{1,0,Folder,L"Work",L""},{2,1,Folder,L"Music",L""},
                 {3,2,Separator,L"",L""},{4,2,Bookmark,L"تست",L"https://bookmark.test/"}};
        marks().insert(nodes().back().url);
        save(w);
        readTree();
    }
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_TREEVIEW_CLASSES};
    InitCommonControlsEx(&init);
    Manager m;
    auto dlg=CreateDialogParam(GetModuleHandle(nullptr),MAKEINTRESOURCE(120),w,manager,(LPARAM)&m);
    if(!dlg) return false;
    auto tree=GetDlgItem(dlg,121);
    bool ok=TreeView_GetCount(tree)==5;
    DestroyWindow(dlg);
    if(!findNode(4)) return false;
    Node copy=*findNode(4);
    dlg=CreateDialogParam(GetModuleHandle(nullptr),MAKEINTRESOURCE(110),w,editor,(LPARAM)&copy);
    if(!dlg) return false;
    ok=ok&&SendDlgItemMessage(dlg,113,CB_GETCOUNT,0,0)==3;
    DestroyWindow(dlg);
    return ok&&inside(4,1)&&!inside(1,4)&&findNode(3)&&findNode(3)->kind==Separator&&
           savedTitle(L"https://bookmark.test/")==L"تست";
}
#endif
