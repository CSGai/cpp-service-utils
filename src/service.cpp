#include "service.hpp"

#include "log.hpp"
#include "stop.hpp"

#include <exception>
#include <functional>
#include <string_view>

namespace utils::service
{

int run(std::string_view name, const std::function<int()>& body)
{
    // the crash lines carry the name, so it is set first
    log::set_service(name);
    log::install_crash_handlers();
    stop::install_handlers();

    try
    {
        log::set_level(log::env_level());

        return body();
    }
    catch (const std::exception& e)
    {
        log::error("main", "fatal error", {{"err", e.what()}});

        return 1;
    }
}

} // namespace utils::service
