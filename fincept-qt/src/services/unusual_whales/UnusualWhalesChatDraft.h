#pragma once

#include "services/unusual_whales/UnusualWhalesExplorerData.h"

#include <QDateTime>

namespace fincept::unusualwhales {

/// An editable excerpt of one displayed result, using documented public market fields.
/// Returns empty for a row without usable values. API keys, request headers and URLs are never inputs.
QString row_chat_draft(const Dataset& dataset, const Inputs& applied_inputs, const QJsonObject& row, bool sample,
                       const QDateTime& retrieved_at);

} // namespace fincept::unusualwhales
