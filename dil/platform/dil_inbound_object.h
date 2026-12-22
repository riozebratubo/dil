// `Inbound { }` -- links that open the app and what is shared to it, as an
// element. dil/controls/inbound/inbound.dil declares it as a
// `native object` over this class:
//
//     Inbound {
//         onLinkOpened: { router.open(url) }                  // myapp://item/42
//         onShared: { notes.add(text, files) }                // from a share sheet
//     }
//
// The link that started the app arrives as linkOpened too, once the screen is
// built; `launchUrl` reads it at any time. Handlers run on the frame thread.
#pragma once

#include "dil/platform/dil_inbound.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dil {

template <typename... A>
struct InboundSignal
{
    std::vector<std::function<void(A...)>> slots;
    int connect(std::function<void(A...)> f)
    {
        slots.push_back(std::move(f));
        return (int)slots.size();
    }
    void operator()(A... a) const
    {
        for (const auto& f : slots)
            f(a...);
    }
};

class InboundObject
{
public:
    InboundObject();
    ~InboundObject();
    InboundObject(const InboundObject&)            = delete;
    InboundObject& operator=(const InboundObject&) = delete;

    std::string getLaunchUrl() const { return platform::launch_url(); }
    std::string getLastUrl() const { return last_url_; }
    int         getLinkCount() const { return links_; }
    std::string getLastText() const { return last_text_; }
    std::string getLastSubject() const { return last_subject_; }
    std::vector<std::string> getLastFiles() const { return last_files_; }
    int         getShareCount() const { return shares_; }

    InboundSignal<std::string>                                                     linkOpened;
    InboundSignal<std::string, std::vector<std::string>, std::vector<std::string>> shared;

private:
    std::shared_ptr<InboundObject*> alive_;   // null once gone: what the listeners check
    int link_id_  = 0;
    int share_id_ = 0;
    std::string last_url_, last_text_, last_subject_;
    std::vector<std::string> last_files_;
    int links_  = 0;
    int shares_ = 0;
};

} // namespace dil
