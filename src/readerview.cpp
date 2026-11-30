#include "readerview.h"

#include <QFontInfo>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPair>
#include <QToolTip>

#include "database.h"

namespace {

bool isKanjiChar(QChar c) {
    const ushort u = c.unicode();
    return (u >= 0x4E00 && u <= 0x9FFF) || (u >= 0x3400 && u <= 0x4DBF) || u == 0x3005;
}

bool hasKanji(const QString &s) {
    for (QChar c : s)
        if (isKanjiChar(c)) return true;
    return false;
}

// カ -> か (para comparar o katakana da escrita com a leitura em hiragana)
QChar toHiragana(QChar c) {
    const ushort u = c.unicode();
    return (u >= 0x30A1 && u <= 0x30F6) ? QChar(ushort(u - 0x60)) : c;
}

struct Seg {
    QString text;
    bool kanji;
};

// 泣きじゃくる -> [泣 (kanji)] [きじゃくる (kana)]
QList<Seg> splitSegments(const QString &s) {
    QList<Seg> out;
    for (QChar c : s) {
        const bool k = isKanjiChar(c);
        if (out.isEmpty() || out.last().kanji != k) out.append({QString(), k});
        out.last().text += c;
    }
    return out;
}

// Casa a leitura com os blocos: o kana da escrita tem que aparecer igual na leitura,
// e o que sobra entre eles é a leitura de cada bloco de kanji.
bool matchReading(const QList<Seg> &segs, int si, const QString &r, int rp, QStringList &out) {
    if (si == segs.size()) return rp == r.size();
    const Seg &sg = segs[si];

    if (!sg.kanji) {
        if (rp + sg.text.size() > r.size()) return false;
        for (int k = 0; k < sg.text.size(); ++k)
            if (toHiragana(sg.text[k]) != toHiragana(r[rp + k])) return false;
        out << QString();  // kana não leva furigana
        if (matchReading(segs, si + 1, r, rp + sg.text.size(), out)) return true;
        out.removeLast();
        return false;
    }

    for (int len = 1; rp + len <= r.size(); ++len) {  // tenta leituras curtas primeiro
        out << r.mid(rp, len);
        if (matchReading(segs, si + 1, r, rp + len, out)) return true;
        out.removeLast();
    }
    return false;
}

// 泣きじゃくる + なきじゃくる -> [(泣, な), (きじゃくる, "")]
// 思い出す + おもいだす       -> [(思, おも), (い, ""), (出, だ), (す, "")]
// Aceita leitura parcial para um único bloco de kanji; nos demais casos,
// se não houver alinhamento, usa furigana sobre a palavra inteira.
QList<QPair<QString, QString>> alignReading(const QString &surface, const QString &reading) {
    const QString r = reading.trimmed();
    if (r.isEmpty() || !hasKanji(surface)) return {{surface, QString()}};

    const QList<Seg> segs = splitSegments(surface);
    QStringList readings;
    if (!matchReading(segs, 0, r, 0, readings)) {
        // Aceita também a leitura cadastrada apenas para o kanji, sem okurigana.
        // Só é possível atribuí-la sem ambiguidade quando há um único bloco.
        int kanjiBlocks = 0;
        for (const Seg &sg : segs)
            if (sg.kanji) ++kanjiBlocks;

        bool kanaOnly = true;
        for (QChar c : r) {
            const ushort k = toHiragana(c).unicode();
            if (!((k >= 0x3041 && k <= 0x3096) || k == 0x30FC)) {
                kanaOnly = false;
                break;
            }
        }

        if (kanjiBlocks == 1 && kanaOnly) {
            QList<QPair<QString, QString>> out;
            for (const Seg &sg : segs)
                out.append({sg.text, sg.kanji ? r : QString()});
            return out;
        }

        // Sem alinhamento seguro (por exemplo, vários blocos de kanji),
        // preserva o comportamento anterior em vez de adivinhar a divisão.
        return {{surface, r}};
    }

    QList<QPair<QString, QString>> out;
    for (int i = 0; i < segs.size(); ++i) out.append({segs[i].text, readings[i]});
    return out;
}

QString esc(const QString &s) { return s.toHtmlEscaped().replace('\n', "<br>"); }

constexpr int kMargin = 16, kGap = 32, kPad = 12;

}  // namespace

ReaderView::ReaderView(QWidget *parent) : QWidget(parent) {
    setMouseTracking(true);
}

void ReaderView::setWork(qint64 workId) {
    work_ = workId;
    reload();
}

void ReaderView::reload() {
    loadData();
    doLayout();
    update();
}

void ReaderView::setShowFurigana(bool on) {
    showFuri_ = on;
    doLayout();
    update();
}

void ReaderView::setPtMode(PtMode mode) {
    mode_ = mode;
    doLayout();
    update();
}

QFont ReaderView::jpFont() const {
    QFont f = font();
    f.setPointSizeF(QFontInfo(font()).pointSizeF() * 1.7);
    return f;
}

QFont ReaderView::furiFont() const {
    QFont f = font();
    f.setPointSizeF(QFontInfo(font()).pointSizeF() * 0.85);
    return f;
}

// Lê o banco e quebra cada frase em "unidades" (palavra cadastrada ou 1 caractere).
void ReaderView::loadData() {
    rows_.clear();
    hoverRow_ = hoverUnit_ = -1;
    if (work_ < 0) return;

    const QHash<QString, Word> words = Database::words(work_);
    int maxLen = 1;
    for (auto it = words.cbegin(); it != words.cend(); ++it)
        maxLen = qMax(maxLen, int(it.key().size()));

    for (const Sentence &s : Database::sentences(work_)) {
        Row r;
        r.ptNatural = s.natural;
        r.ptLiteral = s.literal;

        QString t = s.jp;
        t.replace('\n', ' ');
        int i = 0;
        while (i < t.size()) {
            Unit u;
            int len = qMin(maxLen, int(t.size() - i));
            bool hit = false;
            for (; len >= 1; --len) {  // palavra cadastrada mais longa primeiro
                const auto it = words.constFind(t.mid(i, len));
                if (it == words.cend()) continue;

                const Word &w = it.value();
                u.known = true;
                for (const auto &pr : alignReading(w.surface, w.reading))
                    u.pieces.append({pr.first, pr.second});

                // Tooltip: palavra e leitura, classe e forma em que aparece, tradução...
                QStringList info;
                if (!w.wordClass.isEmpty()) info << esc(w.wordClass);
                if (!w.wordForm.isEmpty()) info << esc(w.wordForm);

                u.tip = "<b>" + esc(w.surface) + "</b>";
                if (!w.reading.isEmpty()) u.tip += " 【" + esc(w.reading) + "】";
                if (!info.isEmpty()) u.tip += "<br><small>" + info.join(" · ") + "</small>";
                if (!w.pt.isEmpty()) u.tip += "<br>" + esc(w.pt);
                if (!w.en.isEmpty()) u.tip += "<br><i>" + esc(w.en) + "</i>";
                if (!w.dictionaryForm.isEmpty() && w.dictionaryForm != w.surface)
                    u.tip += "<br>Forma de dicionário: <b>" + esc(w.dictionaryForm) + "</b>";
                hit = true;
                break;
            }
            if (!hit) {
                u.pieces.append({t.mid(i, 1), QString()});
                len = 1;
            }
            r.units.append(u);
            i += len;
        }
        rows_.append(r);
    }
}

// Calcula posição de cada unidade (quebra de linha) e altura de cada frase.
void ReaderView::doLayout() {
    const int colW = qMax(200, (width() - 2 * kMargin - kGap) / 2);

    QFont fp = font();
    fp.setPointSizeF(QFontInfo(font()).pointSizeF() + 1);
    const QFontMetrics fm(jpFont()), fms(furiFont()), fmp(fp);
    const int furiH = showFuri_ ? fms.height() : 0;
    const int lineH = furiH + fm.height() + 6;

    int y = 0;
    for (Row &r : rows_) {
        r.y = y;
        int x = 0, line = 0;
        for (Unit &u : r.units) {
            int w = 0;
            for (Piece &pc : u.pieces) {
                pc.wText = fm.horizontalAdvance(pc.text);
                pc.wFuri = (showFuri_ && !pc.furi.isEmpty()) ? fms.horizontalAdvance(pc.furi) : 0;
                pc.w = qMax(pc.wText, pc.wFuri);  // o furigana pode alargar o bloco do kanji
                w += pc.w;
            }
            if (x > 0 && x + w > colW) {  // japonês pode quebrar em qualquer ponto
                x = 0;
                ++line;
            }
            u.rect = QRect(kMargin + x, y + kPad + line * lineH, w, lineH);
            x += w;
        }
        const int jpH = (line + 1) * lineH;

        r.ptText = mode_ == Literal ? r.ptLiteral : mode_ == Natural ? r.ptNatural : QString();
        const QRect pr = fmp.boundingRect(QRect(0, 0, colW, 100000), Qt::TextWordWrap, r.ptText);
        r.ptRect = QRect(kMargin + colW + kGap, y + kPad, colW, pr.height());

        r.h = qMax(jpH, pr.height()) + 2 * kPad;
        y += r.h;
    }
    setMinimumHeight(rows_.isEmpty() ? 0 : y + kMargin);
}

void ReaderView::resizeEvent(QResizeEvent *) {
    if (width() == lastWidth_) return;
    lastWidth_ = width();
    doLayout();
    update();
}

void ReaderView::paintEvent(QPaintEvent *e) {
    QPainter p(this);
    p.fillRect(e->rect(), palette().base());

    if (rows_.isEmpty()) {
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(rect().adjusted(kMargin, kMargin, -kMargin, -kMargin),
                   Qt::AlignTop | Qt::TextWordWrap,
                   "Nenhuma frase nesta obra ainda. Adicione na aba \"Frases\".");
        return;
    }

    const QFont fj = jpFont(), fs = furiFont();
    const QFontMetrics fm(jpFont()), fms(furiFont());
    const int furiH = showFuri_ ? fms.height() : 0;
    const QColor textColor = palette().color(QPalette::Text);
    QColor hl = palette().color(QPalette::Highlight);
    hl.setAlpha(70);

    QFont fp = font();
    fp.setPointSizeF(QFontInfo(font()).pointSizeF() + 1);

    for (int i = 0; i < rows_.size(); ++i) {
        const Row &r = rows_[i];
        if (r.y + r.h < e->rect().top() || r.y > e->rect().bottom()) continue;

        p.setPen(palette().color(QPalette::Mid));
        p.drawLine(kMargin, r.y + r.h, width() - kMargin, r.y + r.h);

        for (int j = 0; j < r.units.size(); ++j) {
            const Unit &u = r.units[j];
            if (i == hoverRow_ && j == hoverUnit_) p.fillRect(u.rect, hl);

            const int baseLine = u.rect.top() + furiH + fm.ascent();
            int x = u.rect.left();
            for (const Piece &pc : u.pieces) {
                p.setFont(fj);
                p.setPen(textColor);
                p.drawText(QPoint(x + (pc.w - pc.wText) / 2, baseLine), pc.text);

                if (pc.wFuri > 0) {  // furigana centralizado só sobre este bloco de kanji
                    p.setFont(fs);
                    p.setPen(palette().color(QPalette::PlaceholderText));
                    p.drawText(QPoint(x + (pc.w - pc.wFuri) / 2, u.rect.top() + fms.ascent()),
                               pc.furi);
                }
                x += pc.w;
            }

            if (u.known) {  // pontilhado = palavra cadastrada (passe o mouse)
                QPen pen(palette().color(QPalette::PlaceholderText), 1, Qt::DotLine);
                p.setPen(pen);
                const int yl = u.rect.bottom() - 2;
                p.drawLine(u.rect.left(), yl, u.rect.right(), yl);
            }
        }

        p.setFont(fp);
        p.setPen(textColor);
        p.drawText(r.ptRect, Qt::TextWordWrap, r.ptText);
    }
}

void ReaderView::mouseMoveEvent(QMouseEvent *e) {
    int hr = -1, hu = -1;
    for (int i = 0; i < rows_.size(); ++i) {
        const Row &r = rows_[i];
        if (e->pos().y() < r.y || e->pos().y() >= r.y + r.h) continue;
        for (int j = 0; j < r.units.size(); ++j) {
            if (r.units[j].known && r.units[j].rect.contains(e->pos())) {
                hr = i;
                hu = j;
                break;
            }
        }
        break;  // só uma frase contém essa coordenada y
    }

    if (hr != hoverRow_ || hu != hoverUnit_) {
        hoverRow_ = hr;
        hoverUnit_ = hu;
        update();
    }
    if (hr >= 0)
        QToolTip::showText(e->globalPosition().toPoint(), rows_[hr].units[hu].tip, this);
    else
        QToolTip::hideText();
}

void ReaderView::leaveEvent(QEvent *) {
    hoverRow_ = hoverUnit_ = -1;
    QToolTip::hideText();
    update();
}
