// Read-only list models published to QML (CONTRACT-ui-core §2–§3). Rows are rebuilt by AppController;
// statuses are derived from the project, never stored separately.
#pragma once

#include <QAbstractListModel>
#include <QStringList>

#include <vector>

namespace fkapp {

struct ScanRow {
    QString scanId, name, path, sizeText, depthText, iccText, dpiText, state, error, thumb;
    int itemCount = 0;
    int needReview = 0;
    bool current = false;
};

struct ItemRow {
    QString itemId, scanId, label, scanName, filmType, thumb, confidence; // confidence: high/medium/low
    QString detection;                                                    // auto/template/manual
    bool reviewed = false, excluded = false, exported = false, relinked = false, composited = false,
         finalExported = false, current = false, selected = false, scanCell = false;
    int edits = 0;
    int rating = 0; // U033: the library data drawn on the filmstrip cell
    QString pick, colorLabel;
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
        CurrentRole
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
    int rating = 0, prints = 0;
    bool current = false, selected = false, missing = false, excluded = false;
};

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
        ExcludedRole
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
