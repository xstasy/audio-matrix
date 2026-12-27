#pragma once

#include <QDateTime>
#include <QFile>
#include <QFileInfo>

namespace Maxwell {
// Accumulate all transactions in one refresh. A partial report, ACK, or
// transport failure is different from a run of successful empty reads.
struct Poll {
    bool silent = true;
    bool answered = false;
};

class Recovery {
  public:
    explicit Recovery(const QString &marker) : marker(marker), latched(QFile::exists(marker)) {}

    template<class Idle, class Probe>
    bool shouldReset(Poll round, qint64 now, Idle idle, Probe receiverSilent) {
        if (round.answered || !round.silent) {
            misses = 0;
            // Re-arm only on a real headset reading, with a minimum minute
            // between resets even if the receiver keeps flapping.
            if (round.answered && latched &&
                QFileInfo(marker).lastModified().secsTo(QDateTime::currentDateTime()) >= 60)
                latched = !QFile::remove(marker);
            return false;
        }
        if (latched || now < nextCheck) return false;
        nextCheck = now + 4000;
        if (++misses < 3) return false;
        // Wait for an idle snapshot before probing. Check again after the
        // 1.5 s transaction in case a call started in the meantime.
        nextCheck = now + 10000;
        if (!idle()) return false;
        if (!receiverSilent()) {
            misses = 0;
            return false;
        }
        return idle();
    }

    // Claim before the ioctl. The monitor can be killed during USB reset,
    // and the replacement reader may have a different card and hidraw ID.
    bool claim() {
        QFile file(marker);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
        latched = true;
        return true;
    }

  private:
    QString marker;
    bool latched;
    int misses = 0;
    qint64 nextCheck = 0;
};
} // namespace Maxwell
