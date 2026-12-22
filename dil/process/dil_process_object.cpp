// `Process { }` -- see dil_process_object.h.
#include "dil/process/dil_process_object.h"

namespace dil {

bool ProcessClient::start()
{
    proc_.kill();   // a running one is replaced; its callbacks go with its handle
    proc_      = process::Process::start(opt_);
    exit_code_ = -1;
    error_     = proc_.error();
    if (!proc_.valid())
    {
        errorOccurred(error_);
        return false;
    }
    proc_.on_stdout([this](const std::string& s) { standardOutputReceived(s); });
    proc_.on_stderr([this](const std::string& s) { standardErrorReceived(s); });
    proc_.on_exit([this](int code) {
        exit_code_ = code;
        finished(code);
    });
    started();
    return true;
}

bool ProcessClient::startWith(const std::string& program, const std::vector<std::string>& arguments)
{
    opt_.program = program;
    opt_.args    = arguments;
    return start();
}

void ProcessClient::setEnv(const std::string& name, const std::string& value)
{
    for (auto& e : opt_.env)
        if (e.first == name)
        {
            e.second = value;
            return;
        }
    opt_.env.emplace_back(name, value);
}

} // namespace dil
