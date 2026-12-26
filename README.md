# cpp-service-utils

Small C++20 utilities for long-running HTTP services, built as one static library, `service_utils`.
Linux and Windows.

## Utils

| Header | Holds |
| --- | --- |
| `service.hpp` | the service runner: logging, crash and stop handlers, then the service body |
| `stop.hpp` | the two-level process stop (graceful, forced) and sleeps a stop ends |
| `log.hpp` | one JSON object per stdout line, and crash lines |
| `http.hpp` | cpr requests a stop aborts, conditional fetches and retries |
| `env_readers.hpp` | typed reads of environment variables |
| `datetime.hpp` | UTC and New York time, stamp parsing, calendar boundaries |
| `json.hpp` | typed looks at one key of a JSON object |
| `Scheduler.hpp` | interval, daily and long-running tasks on their own threads |
| `Aggregate.hpp` | a round-based queue and a sender that posts its rounds |

## Use

```cmake
include(FetchContent)

FetchContent_Declare(
    service_utils
    GIT_REPOSITORY https://github.com/CSGai/cpp-service-utils.git
    GIT_TAG        v1.0.0
)
FetchContent_MakeAvailable(service_utils)

target_link_libraries(your_target PRIVATE service_utils)
```

```cpp
#include <service_utils/log.hpp>
```

## Dependencies

Fetched by the library, so a project using it declares neither:

- [cpr](https://github.com/libcpr/cpr) 1.10.5
- [nlohmann/json](https://github.com/nlohmann/json) v3.12.0, with `JSON_ImplicitConversions` OFF unless set before the fetch
- [GoogleTest](https://github.com/google/googletest) v1.18.0, only for the library's own tests

Requires CMake 3.21 or newer. On Linux, GCC 14 or newer, and curl needs the OpenSSL development files.

## Build and test

```sh
cmake -B build -S .
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## Licence

[Apache-2.0](LICENSE)
