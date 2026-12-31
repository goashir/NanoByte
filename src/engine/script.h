#pragma once
#ifdef BROWSER_SMOKE_TEST
#include "markup.h"

namespace web {
using ScriptNodeIds=std::unordered_map<const lxb_dom_node_t*,DomNodeId>;
struct ScriptLoop {
    virtual ~ScriptLoop()=default;
    virtual unsigned delay() const=0;
    virtual bool runTask()=0;
};
std::unique_ptr<ScriptLoop> runFixtureScript(lxb_html_document_t*,ScriptNodeIds&);
}
#endif
