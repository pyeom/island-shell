#include "richtext.h"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace island {

namespace {

const QRegularExpression& knownTag() {
    static const QRegularExpression re(
        uR"re(<(/?)(a|b|i|u|br|p|div|span|strong|em|ul|ol|li)\b([^>]*)>)re"_s,
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

QString decodeEntities(QString s) {
    static const QRegularExpression numeric(uR"re(&#(x?)([0-9a-fA-F]+);)re"_s);
    QString out;
    qsizetype last = 0;
    for (auto it = numeric.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        out += s.mid(last, m.capturedStart() - last);
        bool ok = false;
        const uint code = m.captured(2).toUInt(&ok, m.captured(1).isEmpty() ? 10 : 16);
        out += ok && code > 0 && code < 0x110000 ? QString::fromUcs4(reinterpret_cast<const char32_t*>(&code), 1)
                                                 : m.captured(0);
        last = m.capturedEnd();
    }
    out += s.mid(last);
    out.replace("&nbsp;"_L1, " "_L1);
    out.replace("&lt;"_L1, "<"_L1);
    out.replace("&gt;"_L1, ">"_L1);
    out.replace("&quot;"_L1, "\""_L1);
    out.replace("&apos;"_L1, "'"_L1);
    out.replace("&amp;"_L1, "&"_L1); // last, so "&amp;lt;" stays "&lt;"
    return out;
}

bool safeHref(const QString& href) {
    const auto lower = href.trimmed().toLower();
    return lower.startsWith("http://"_L1) || lower.startsWith("https://"_L1) ||
           lower.startsWith("mailto:"_L1) || lower.startsWith("tel:"_L1);
}

QString anchor(const QString& href, const QString& label) {
    return u"<a href=\""_s + href.toHtmlEscaped() + u"\">"_s + label.toHtmlEscaped() + u"</a>"_s;
}

// Plain text → escaped HTML with links; newlines become <br>.
QString linkify(const QString& text) {
    static const QRegularExpression link(
        uR"re((?:https?://|www\.)[^\s<>"]+|[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,})re"_s,
        QRegularExpression::CaseInsensitiveOption);
    QString out;
    qsizetype last = 0;
    for (auto it = link.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        QString url = m.captured(0);
        // Punctuation after a link belongs to the sentence; a closing
        // bracket too, unless the link opened one (Wikipedia URLs).
        while (!url.isEmpty()) {
            const QChar c = url.back();
            if (u".,;:!?'"_s.contains(c) ||
                (c == u')' && url.count(u'(') < url.count(u')')) ||
                (c == u']' && url.count(u'[') < url.count(u']'))) {
                url.chop(1);
                continue;
            }
            break;
        }
        if (url.isEmpty())
            continue;
        out += text.mid(last, m.capturedStart() - last).toHtmlEscaped();
        QString href = url;
        if (url.contains(u'@') && !url.contains(u'/'))
            href = u"mailto:"_s + url;
        else if (url.startsWith("www."_L1, Qt::CaseInsensitive))
            href = u"https://"_s + url;
        out += anchor(href, url);
        last = m.capturedStart() + url.size();
    }
    out += text.mid(last).toHtmlEscaped();
    out.replace(u'\n', "<br>"_L1);
    return out;
}

} // namespace

QString descriptionToHtml(const QString& description) {
    QString text = description;
    text.replace("\r\n"_L1, "\n"_L1);
    if (!knownTag().match(text).hasMatch())
        return linkify(text);

    static const QRegularExpression hrefAttr(
        uR"re(href\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+)))re"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression otherTag(uR"re(<[^>]*>)re"_s);

    QString out;
    bool inAnchor = false;
    QString anchorHref;
    QString anchorLabel;
    // A text run: inside a link it is the label, outside it gets linkified.
    auto addText = [&](const QString& raw) {
        QString plain = raw;
        plain.remove(otherTag); // unknown tags (<font>, <o:p>...): dropped
        plain = decodeEntities(plain);
        if (inAnchor)
            anchorLabel += plain;
        else
            out += linkify(plain);
    };

    qsizetype last = 0;
    bool afterNewline = false; // Google writes "\n<br>" for one break
    for (auto it = knownTag().globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        const QString before = text.mid(last, m.capturedStart() - last);
        addText(before);
        if (!before.isEmpty())
            afterNewline = before.endsWith(u'\n');
        last = m.capturedEnd();

        const bool closing = !m.captured(1).isEmpty();
        const QString tag = m.captured(2).toLower();
        if (tag == "a"_L1) {
            if (!closing) {
                const auto h = hrefAttr.match(m.captured(3));
                const QString href = decodeEntities(h.captured(1) + h.captured(2) + h.captured(3)).trimmed();
                if (safeHref(href)) {
                    inAnchor = true;
                    anchorHref = href;
                    anchorLabel.clear();
                }
            } else if (inAnchor) {
                inAnchor = false;
                out += anchor(anchorHref, anchorLabel.trimmed().isEmpty() ? anchorHref : anchorLabel);
            }
            afterNewline = false;
            continue;
        }
        if (inAnchor)
            continue; // formatting inside a link label: dropped
        if (tag == "br"_L1) {
            if (!afterNewline)
                out += "<br>"_L1;
            afterNewline = false;
        } else if (tag == "b"_L1 || tag == "strong"_L1) {
            out += closing ? "</b>"_L1 : "<b>"_L1;
        } else if (tag == "i"_L1 || tag == "em"_L1) {
            out += closing ? "</i>"_L1 : "<i>"_L1;
        } else if (tag == "u"_L1) {
            out += closing ? "</u>"_L1 : "<u>"_L1;
        } else if (tag == "li"_L1 && !closing) {
            out += u"<br>• "_s;
        } else if ((tag == "p"_L1 || tag == "div"_L1) && closing) {
            out += "<br>"_L1;
        }
    }
    addText(text.mid(last));
    if (inAnchor)
        out += anchor(anchorHref, anchorLabel.trimmed().isEmpty() ? anchorHref : anchorLabel);
    return out;
}

} // namespace island
