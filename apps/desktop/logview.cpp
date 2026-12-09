// SPDX-License-Identifier: GPL-3.0-only
#include "logview.h"
#include "theme.h"
#include <QDesktopServices>
#include <QMouseEvent>
#include <QSyntaxHighlighter>
namespace {
struct Link {
    int start, length;
    QUrl url;
};
QList<Link> links(const QString &text) {
    static const QRegularExpression pattern(R"(https?://[^\s<>"'\x00-\x20\x7f]+)",
                                            QRegularExpression::CaseInsensitiveOption);
    QList<Link> found;
    auto matches = pattern.globalMatch(text);
    while (matches.hasNext()) {
        const auto match = matches.next();
        auto value = match.captured();
        while (!value.isEmpty()) {
            const auto last = value.back();
            bool punctuation = QStringLiteral(".,;:!?。，；：！？").contains(last);
            for (auto pair : {qMakePair('(', ')'), qMakePair('[', ']'), qMakePair('{', '}')})
                if (last == pair.second && value.count(pair.second) > value.count(pair.first))
                    punctuation = true;
            if (!punctuation)
                break;
            value.chop(1);
        }
        QUrl url(value, QUrl::StrictMode);
        if (url.isValid() && !url.host().isEmpty() &&
            (url.scheme().compare("http", Qt::CaseInsensitive) == 0 ||
             url.scheme().compare("https", Qt::CaseInsensitive) == 0))
            found << Link{int(match.capturedStart()), int(value.size()), url};
    }
    return found;
}
class LinkHighlighter : public QSyntaxHighlighter {
  public:
    explicit LinkHighlighter(QTextDocument *document) : QSyntaxHighlighter(document) {}
    void highlightBlock(const QString &text) override {
        QTextCharFormat format;
        format.setForeground(QColor(theme::accent));
        format.setFontUnderline(true);
        for (const auto &link : links(text))
            setFormat(link.start, link.length, format);
    }
};
} // namespace
LogView::LogView(QWidget *parent) : QPlainTextEdit(parent) {
    setMouseTracking(true);
    viewport()->setMouseTracking(true);
    new LinkHighlighter(document());
    linkActivated = [](const QUrl &url) { QDesktopServices::openUrl(url); };
}
QUrl LogView::urlAt(QPoint point) const {
    const auto cursor = cursorForPosition(point);
    const auto position = cursor.positionInBlock();
    // cursorForPosition clamps to the nearest line; blank space below the text is not a link.
    const auto rect = cursorRect(cursor);
    if (point.y() < rect.top() || point.y() > rect.bottom())
        return {};
    for (const auto &link : links(cursor.block().text()))
        if (position >= link.start && position < link.start + link.length)
            return link.url;
    return {};
}
void LogView::mousePressEvent(QMouseEvent *event) {
    pressedPosition = event->position().toPoint();
    pressedUrl = event->button() == Qt::LeftButton ? urlAt(pressedPosition) : QUrl{};
    QPlainTextEdit::mousePressEvent(event);
}
void LogView::mouseMoveEvent(QMouseEvent *event) {
    const auto url = urlAt(event->position().toPoint());
    viewport()->setCursor(url.isEmpty() ? Qt::IBeamCursor : Qt::PointingHandCursor);
    setToolTip(url.toDisplayString());
    QPlainTextEdit::mouseMoveEvent(event);
}
void LogView::mouseReleaseEvent(QMouseEvent *event) {
    const auto url = urlAt(event->position().toPoint());
    const bool activate = event->button() == Qt::LeftButton && !pressedUrl.isEmpty() && url == pressedUrl &&
                          (event->position().toPoint() - pressedPosition).manhattanLength() <
                              QApplication::startDragDistance() &&
                          !textCursor().hasSelection() && !(event->modifiers() & Qt::ShiftModifier);
    pressedUrl.clear();
    QPlainTextEdit::mouseReleaseEvent(event);
    if (activate && linkActivated)
        linkActivated(url);
}
void LogView::mouseDoubleClickEvent(QMouseEvent *event) {
    pressedUrl.clear();
    QPlainTextEdit::mouseDoubleClickEvent(event);
    if (urlAt(event->position().toPoint()).isEmpty() && lineClicked)
        lineClicked(cursorForPosition(event->position().toPoint()).block().text());
}
void LogView::leaveEvent(QEvent *event) {
    viewport()->setCursor(Qt::IBeamCursor);
    setToolTip({});
    QPlainTextEdit::leaveEvent(event);
}
