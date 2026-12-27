// Read-only list models published to QML (CONTRACT-ui-core §2–§3). Rows are rebuilt by AppController;
// statuses are derived from the project, never stored separately.
#pragma once

#include <QAbstractListModel>
#include <QStringList>

#include <functional>
#include <vector>

namespace fkapp {

struct ScanRow {
    QString scanId, name, path, sizeText, depthText, iccText, dpiText, state, error, thumb;
    int itemCount = 0;
    int needReview = 0;
    bool current = false, selected = false;
    friend bool operator==(const ScanRow&, const ScanRow&) = default;
};

struct ItemRow {
    QString itemId, scanId, label, scanName, filmType, thumb, confidence; // confidence: high/medium/low
    QString detection;                                                    // auto/template/manual
    bool reviewed = false, excluded = false, exported = false, relinked = false, composited = false,
         finalExported = false, current = false, selected = false, scanCell = false;
    int edits = 0;
    int rating = 0; // U033: the library data drawn on the filmstrip cell
    QString pick, colorLabel;
    friend bool operator==(const ItemRow&, const ItemRow&) = default;
};

class ScanListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
  public:
    enum Roles {
        ScanIdRole = Qt::UserRole + 1,
        NameRole,
        PathRole,
        SizeRole,
        DepthRole,
        IccRole,
        DpiRole,
        StateRole,
        ErrorRole,
        ThumbRole,
        ItemCountRole,
        NeedReviewRole,
        CurrentRole,
        SelectedRole
    };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex& = {}) const override { return static_cast<int>(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(rows_.size()); }
    void setRows(std::vector<ScanRow> rows);
    Q_INVOKABLE QString scanIdAt(int row) const;
    Q_INVOKABLE int indexOf(const QString& scanId) const;

  Q_SIGNALS:
    void countChanged();

  private:
    std::vector<ScanRow> rows_;
};

class ItemListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
  public:
    enum Roles {
        ItemIdRole = Qt::UserRole + 1,
        ScanIdRole,
        LabelRole,
        ScanNameRole,
        FilmTypeRole,
        ThumbRole,
        ConfidenceRole,
        DetectionRole,
        ReviewedRole,
        ExcludedRole,
        ExportedRole,
        RelinkedRole,
        CompositedRole,
        FinalExportedRole,
        CurrentRole,
        SelectedRole,
        ScanCellRole,
        EditsRole,
        RatingRole,
        PickRole,
        ColorLabelRole
    };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex& = {}) const override { return static_cast<int>(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(rows_.size()); }
    void setRows(std::vector<ItemRow> rows);
    Q_INVOKABLE int indexOf(const QString& itemId) const;

  Q_SIGNALS:
    void countChanged();

  private:
    std::vector<ItemRow> rows_;
};

/// UX-05 (U020): one cell of the library grid — a print or a scan, in display order (sorted, filtered).
struct LibraryRow {
    QString id, scanId, kind; // kind: "print" or "scan"
    QString title, subtitle, thumb, pick, colorLabel;
    QStringList textLabels;
    QStringList badges; // pro-polish §4.6: low, edited, exported, relinked, final (filmstrip order)
    QString status;     // W-12c (#70): a print's workflow and review state, for the cell's tip
    int rating = 0, prints = 0;
    bool current = false, selected = false, missing = false, excluded = false;
    friend bool operator==(const LibraryRow&, const LibraryRow&) = default;
};

/// Audit-perf #5: rows of the same ids in the same order are updated in place, and only the rows that differ
/// are announced (a rating click changes one cell, not every delegate). Returns false when the ids differ
/// (the caller resets the model).
template <class Row, class SameId>
bool updateRowsInPlace(QAbstractListModel& model, std::vector<Row>& rows, std::vector<Row>& next,
                       SameId sameId, const std::function<QModelIndex(int)>& index) {
    if (rows.size() != next.size()) return false;
    for (size_t i = 0; i < rows.size(); ++i)
        if (!sameId(rows[i], next[i])) return false;
    std::vector<Row> old = std::move(rows);
    rows = std::move(next);
    int first = -1;
    for (size_t i = 0; i <= rows.size(); ++i) {
        const bool changed = i < rows.size() && !(rows[i] == old[i]);
        if (changed && first < 0) first = static_cast<int>(i);
        if (!changed && first >= 0) {
            Q_EMIT model.dataChanged(index(first), index(static_cast<int>(i) - 1));
            first = -1;
        }
    }
    return true;
}

class LibraryGridModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
  public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        ScanIdRole,
        KindRole,
        TitleRole,
        SubtitleRole,
        ThumbRole,
        RatingRole,
        PickRole,
        ColorLabelRole,
        TextLabelsRole,
        PrintsRole,
        CurrentRole,
        SelectedRole,
        MissingRole,
        ExcludedRole,
        BadgesRole,
        StatusRole
    };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex& = {}) const override { return static_cast<int>(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(rows_.size()); }
    void setRows(std::vector<LibraryRow> rows);
    Q_INVOKABLE int indexOf(const QString& id) const;
    Q_INVOKABLE QString idAt(int row) const;
    QStringList ids() const;

  Q_SIGNALS:
    void countChanged();

  private:
    std::vector<LibraryRow> rows_;
};

} // namespace fkapp
