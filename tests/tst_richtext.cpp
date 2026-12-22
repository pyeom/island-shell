#include "services/calendar/richtext.h"

#include <QTest>

using namespace island;
using namespace Qt::StringLiterals;

class TestRichText : public QObject {
    Q_OBJECT

private slots:
    void plainLinks() {
        QCOMPARE(descriptionToHtml(u"Únase: https://meet.google.com/abc-defg-hij\nGracias."_s),
                 u"Únase: <a href=\"https://meet.google.com/abc-defg-hij\">https://meet.google.com/abc-defg-hij</a><br>Gracias."_s);
    }

    void trailingPunctuation() {
        QCOMPARE(descriptionToHtml(u"Ver https://x.cl/a."_s),
                 u"Ver <a href=\"https://x.cl/a\">https://x.cl/a</a>."_s);
        QCOMPARE(descriptionToHtml(u"(https://x.cl/a)"_s),
                 u"(<a href=\"https://x.cl/a\">https://x.cl/a</a>)"_s);
        QCOMPARE(descriptionToHtml(u"https://en.wikipedia.org/wiki/Foo_(bar)"_s),
                 u"<a href=\"https://en.wikipedia.org/wiki/Foo_(bar)\">https://en.wikipedia.org/wiki/Foo_(bar)</a>"_s);
    }

    void queryString() {
        QCOMPARE(descriptionToHtml(u"https://tel.meet/x?pin=1&hs=7"_s),
                 u"<a href=\"https://tel.meet/x?pin=1&amp;hs=7\">https://tel.meet/x?pin=1&amp;hs=7</a>"_s);
    }

    void wwwAndEmail() {
        QCOMPARE(descriptionToHtml(u"www.usm.cl o ana@gmail.com"_s),
                 u"<a href=\"https://www.usm.cl\">www.usm.cl</a> o <a href=\"mailto:ana@gmail.com\">ana@gmail.com</a>"_s);
    }

    void escapesPlainText() {
        QCOMPARE(descriptionToHtml(u"a < b & c <3"_s), u"a &lt; b &amp; c &lt;3"_s);
    }

    void googleHtml() {
        // As Google writes them: tags mixed with plain newlines.
        QCOMPARE(descriptionToHtml(u"<b>Programada por</b>\nAna\nana@gmail.com\n<br>Prueba de usabilidad"_s),
                 u"<b>Programada por</b><br>Ana<br><a href=\"mailto:ana@gmail.com\">ana@gmail.com</a><br>Prueba de usabilidad"_s);
    }

    void googleAnchor() {
        QCOMPARE(descriptionToHtml(u"Doc: <a href=\"https://docs.google.com/d/1?a=1&amp;b=2\" target=\"_blank\">el <b>acta</b></a>"_s),
                 u"Doc: <a href=\"https://docs.google.com/d/1?a=1&amp;b=2\">el acta</a>"_s);
        // Google's link redirector style: a bare URL as label stays one link.
        QCOMPARE(descriptionToHtml(u"<a href=\"https://x.cl\">https://x.cl</a>"_s),
                 u"<a href=\"https://x.cl\">https://x.cl</a>"_s);
    }

    void unsafeMarkupIsDropped() {
        QCOMPARE(descriptionToHtml(u"<b>x</b><script>alert(1)</script><a href=\"javascript:alert(1)\">y</a>"_s),
                 u"<b>x</b>alert(1)y"_s);
        QCOMPARE(descriptionToHtml(u"<b>x</b> <img src=x onerror=1>&lt;i&gt;"_s), u"<b>x</b> &lt;i&gt;"_s);
    }

    void breaks() {
        QCOMPARE(descriptionToHtml(u"<p>uno</p><p>dos</p>"_s), u"uno<br>dos<br>"_s);
        QCOMPARE(descriptionToHtml(u"a<br><br>b"_s), u"a<br><br>b"_s);
        QCOMPARE(descriptionToHtml(u"<ul><li>x</li><li>y</li></ul>"_s), u"<br>• x<br>• y"_s);
    }

    void entities() {
        QCOMPARE(descriptionToHtml(u"<b>Caf&eacute;?</b> &#233; &#x41; &amp;lt;"_s),
                 u"<b>Caf&amp;eacute;?</b> é A &amp;lt;"_s);
    }
};

QTEST_GUILESS_MAIN(TestRichText)
#include "tst_richtext.moc"
