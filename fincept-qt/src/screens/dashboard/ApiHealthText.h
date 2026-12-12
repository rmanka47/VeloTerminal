#pragma once

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonObject>
#include <QStringList>

namespace fincept::screens {

class ApiHealthText final {
    Q_DECLARE_TR_FUNCTIONS(ApiHealthText)
  public:
    static QString label(const QJsonObject& reading) {
        if (reading.isEmpty())
            return tr("API LAT: ---");
        const int ms = reading.value("latency_ms").toInt(-1);
        return reading.value("ok").toBool() && ms >= 0 ? tr("API LAT: %1ms").arg(ms) : tr("API LAT: ERR");
    }

    // Both the status bar and Connection Health must describe the same observation.
    static QString tooltip(const QJsonObject& reading) {
        const auto meaning =
            tr("Fincept health check only.\nCheck quote timestamps and broker confirmations separately.");
        if (reading.isEmpty())
            return tr("Waiting for the first health check.\n") + meaning;

        const auto stamp = reading.value("checked_at_ms").toInteger();
        const auto when =
            stamp > 0 ? QDateTime::fromMSecsSinceEpoch(stamp).toString("yyyy-MM-dd HH:mm:ss") : tr("Time unavailable");
        QStringList lines{tr("Fincept API · %1 · %2 local").arg(reading.value("endpoint").toString(), when)};
        if (reading.value("ok").toBool()) {
            lines << tr("GET /health · %1 ms total").arg(reading.value("latency_ms").toInt());
        } else {
            lines << tr("Check failed · %1").arg(reading.value("error").toString());
            if (reading.contains("elapsed_ms"))
                lines << tr("Elapsed %1 ms").arg(reading.value("elapsed_ms").toInt());
        }
        if (reading.contains("send_ms") && reading.contains("wait_ms") && reading.contains("receive_ms")) {
            lines << (reading.value("new_connection").toBool() ? tr("Start to send · %1 ms (new connection)")
                                                               : tr("Start to send · %1 ms"))
                         .arg(reading.value("send_ms").toInt())
                  << tr("Waiting for headers · %1 ms (network and server)").arg(reading.value("wait_ms").toInt())
                  << tr("Receiving response · %1 ms").arg(reading.value("receive_ms").toInt());
        }
        if (reading.contains("handoff_ms"))
            lines << tr("Additional wait for Velo’s interface · %1 ms").arg(reading.value("handoff_ms").toInt());
        if (const auto interval = reading.value("interval_ms").toInteger(); interval > 0)
            lines << tr("Check interval while visible · %1 s").arg(interval / 1000);
        lines << meaning;
        return lines.join(QLatin1Char('\n'));
    }
};

} // namespace fincept::screens
