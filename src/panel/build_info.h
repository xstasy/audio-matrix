#pragma once

#include <QString>

namespace Updates {
struct Build {
    QString version;
    QString architecture;
    QString glibc;
    static Build current();
};
}
