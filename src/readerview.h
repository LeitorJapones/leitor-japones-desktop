#pragma once
#include <QList>
#include <QRect>
#include <QString>
#include <QWidget>

// Mostra as frases da obra: japonês (com furigana opcional) à esquerda e
// português à direita. O furigana vem das palavras cadastradas no banco:
// em cada frase procuramos, da esquerda para a direita, a palavra cadastrada
// mais longa que bate com o texto.
class ReaderView : public QWidget {
    Q_OBJECT
public:
    enum PtMode { Natural, Literal, Hidden };

    explicit ReaderView(QWidget *parent = nullptr);

    void setWork(qint64 workId);
    void reload();  // relê o banco (depois de editar palavras ou frases)
    void setShowFurigana(bool on);
    void setPtMode(PtMode mode);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void leaveEvent(QEvent *) override;

private:
    // Um pedaço da palavra: um bloco de kanji (com furigana) ou um bloco de kana (sem furigana).
    // 泣きじゃくる = [泣 / な] + [きじゃくる]
    struct Piece {
        QString text, furi;
        int wText = 0, wFuri = 0, w = 0;
    };
    struct Unit {
        QList<Piece> pieces;
        QString tip;  // tooltip HTML (só palavras cadastradas)
        bool known = false;
        QRect rect;
    };
    struct Row {
        QList<Unit> units;
        QString ptNatural, ptLiteral, ptText;
        QRect ptRect;
        int y = 0, h = 0;
    };

    void loadData();
    void doLayout();
    QFont jpFont() const;
    QFont furiFont() const;

    qint64 work_ = -1;
    bool showFuri_ = true;
    PtMode mode_ = Natural;
    QList<Row> rows_;
    int lastWidth_ = -1;
    int hoverRow_ = -1, hoverUnit_ = -1;
};
