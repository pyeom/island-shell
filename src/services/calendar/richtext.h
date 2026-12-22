#pragma once

#include <QString>

namespace island {

// An event description as Qt rich text, for a read-only label: URLs,
// www. addresses and e-mail addresses become links, line breaks stay.
// Google writes some descriptions as HTML (<b>, <br>, <a href>, mixed with
// plain newlines): its links and bold/italic/underline are kept, other tags
// dropped, entities decoded. Everything else is escaped, so nothing in a
// description can inject markup. Only http(s), mailto and tel links survive.
QString descriptionToHtml(const QString& description);

} // namespace island
