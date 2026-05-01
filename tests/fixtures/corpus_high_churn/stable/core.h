#ifndef CORE_H
#define CORE_H

#define CORE_VERSION_MAJOR 1
#define CORE_VERSION_MINOR 0
#define CORE_VERSION_PATCH 0

namespace core {

using EntityId = unsigned long long;

enum class Status {
    OK,
    Warning,
    Error
};

struct Point {
    double x;
    double y;
};

} // namespace core

#endif // CORE_H
