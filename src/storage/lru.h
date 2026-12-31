#pragma once
#include <list>
#include <unordered_map>
#include <string>
#include <utility>

// Callers own synchronization. Entries are charged for payload and key bytes.
template<class Value>
class LruCache {
    struct Entry { std::wstring key; Value value; size_t cost; };
    using List=std::list<Entry>;
    List entries;
    std::unordered_map<std::wstring,typename List::iterator> index;
    size_t maxItems,maxBytes,used=0;
public:
    LruCache(size_t items,size_t bytes):maxItems(items),maxBytes(bytes){}
    LruCache(const LruCache&)=delete;
    LruCache& operator=(const LruCache&)=delete;
    size_t size() const {return entries.size();}
    size_t bytes() const {return used;}
    void resize(size_t bytes){
        maxBytes=bytes;
        while(used>maxBytes)erase(entries.back().key);
    }
    void clear(){index.clear();entries.clear();used=0;}
    Value* find(const std::wstring& key){
        auto it=index.find(key);
        if(it==index.end())return nullptr;
        entries.splice(entries.begin(),entries,it->second);
        return &it->second->value;
    }
    void erase(const std::wstring& key){
        auto it=index.find(key);
        if(it==index.end())return;
        used-=it->second->cost;
        entries.erase(it->second);
        index.erase(it);
    }
    template<class Predicate> void eraseIf(Predicate matches){
        for(auto it=entries.begin();it!=entries.end();){
            if(!matches(it->key)){++it;continue;}
            used-=it->cost;
            index.erase(it->key);
            it=entries.erase(it);
        }
    }
    void put(const std::wstring& key,Value value,size_t payload){
        erase(key);
        size_t cost=payload+2*key.size()*sizeof(wchar_t);
        if(cost>maxBytes||!maxItems)return;
        while(entries.size()>=maxItems||used+cost>maxBytes)erase(entries.back().key);
        entries.push_front({key,std::move(value),cost});
        try{index.emplace(key,entries.begin());}
        catch(...){entries.pop_front();throw;}
        used+=cost;
    }
};
