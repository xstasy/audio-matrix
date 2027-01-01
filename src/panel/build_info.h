#pragma once

#include <QString>

namespace Updates {
struct Build {
    QString version;
    QString architecture;
    QString glibc;
    QByteArray key;
    bool local() const { return key.isEmpty(); }
    static Build current();
};
}
