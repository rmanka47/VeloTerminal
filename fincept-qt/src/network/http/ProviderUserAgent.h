#pragma once
#include <QByteArray>
#include <QCoreApplication>

namespace fincept::http {

inline QByteArray application_user_agent() {
    const QByteArray version = QCoreApplication::applicationVersion().toLatin1();
    return version.isEmpty() ? QByteArrayLiteral("VeloTerminal") : QByteArrayLiteral("VeloTerminal/") + version;
}

// Only send the optional operator contact to data sources that ask for it.
inline QByteArray data_user_agent() {
    const QByteArray agent = application_user_agent();
    const QByteArray contact = qgetenv("VELO_DATA_CONTACT").trimmed();
    if (contact.isEmpty() || contact.size() > 254)
        return agent;
    for (char c : contact) {
        if (c < ' ' || c > '~' || c == '(' || c == ')' || c == '\\')
            return agent;
    }
    return agent + " (" + contact + ')';
}

} // namespace fincept::http
