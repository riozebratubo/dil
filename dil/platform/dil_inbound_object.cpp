// `Inbound { }` -- see dil_inbound_object.h.

#include "dil/platform/dil_inbound_object.h"
#include "dil/runtime/dil_after.h"

#include <memory>

namespace dil {

InboundObject::InboundObject()
{
    // Listened for after the element is built: what came before (the launch
    // link) is handed over at the next frame, when the handlers are connected.
    std::shared_ptr<InboundObject*> self = std::make_shared<InboundObject*>(this);
    alive_ = self;
    dil::after(0, [self] {
        InboundObject* o = *self;
        if (!o)
            return;
        o->link_id_ = platform::add_link_listener([self](const std::string& url) {
            if (InboundObject* p = *self)
            {
                p->last_url_ = url;
                ++p->links_;
                p->linkOpened(url);
            }
        });
        o->share_id_ = platform::add_share_listener([self](const platform::Shared& s) {
            if (InboundObject* p = *self)
            {
                p->last_text_    = s.text;
                p->last_subject_ = s.subject;
                p->last_files_   = s.files;
                ++p->shares_;
                p->shared(s.text, s.files, s.mime_types);
            }
        });
    });
}

InboundObject::~InboundObject()
{
    *alive_ = nullptr;
    if (link_id_)
        platform::remove_link_listener(link_id_);
    if (share_id_)
        platform::remove_share_listener(share_id_);
}

} // namespace dil
