#include "Models.hpp"

namespace fkapp {

QVariant ScanListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= static_cast<int>(rows_.size())) return {};
    const ScanRow& r = rows_[static_cast<size_t>(index.row())];
    switch (role) {
    case ScanIdRole:
        return r.scanId;
    case NameRole:
        return r.name;
    case PathRole:
        return r.path;
    case SizeRole:
        return r.sizeText;
    case DepthRole:
        return r.depthText;
    case IccRole:
        return r.iccText;
    case DpiRole:
        return r.dpiText;
    case StateRole:
        return r.state;
    case ErrorRole:
        return r.error;
    case ThumbRole:
        return r.thumb;
    case ItemCountRole:
        return r.itemCount;
    case NeedReviewRole:
        return r.needReview;
    case CurrentRole:
        return r.current;
    case SelectedRole:
        return r.selected;
    default:
        return {};
    }
}

QHash<int, QByteArray> ScanListModel::roleNames() const {
    return {{ScanIdRole, "scanId"},   {NameRole, "name"},           {PathRole, "path"},
            {SizeRole, "sizeText"},   {DepthRole, "depthText"},     {IccRole, "iccText"},
            {DpiRole, "dpiText"},     {StateRole, "state"},         {ErrorRole, "error"},
            {ThumbRole, "thumb"},     {ItemCountRole, "itemCount"}, {NeedReviewRole, "needReview"},
            {CurrentRole, "current"}, {SelectedRole, "selected"}};
}

void ScanListModel::setRows(std::vector<ScanRow> rows) {
    if (updateRowsInPlace(
            *this, rows_, rows, [](const ScanRow& a, const ScanRow& b) { return a.scanId == b.scanId; },
            [this](int r) { return index(r); }))
        return;
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
    Q_EMIT countChanged();
}

QString ScanListModel::scanIdAt(int row) const {
    if (row < 0 || row >= static_cast<int>(rows_.size())) return {};
    return rows_[static_cast<size_t>(row)].scanId;
}

int ScanListModel::indexOf(const QString& scanId) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].scanId == scanId) return static_cast<int>(i);
    return -1;
}

QVariant ItemListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= static_cast<int>(rows_.size())) return {};
    const ItemRow& r = rows_[static_cast<size_t>(index.row())];
    switch (role) {
    case ItemIdRole:
        return r.itemId;
    case ScanIdRole:
        return r.scanId;
    case LabelRole:
        return r.label;
    case ScanNameRole:
        return r.scanName;
    case FilmTypeRole:
        return r.filmType;
    case ThumbRole:
        return r.thumb;
    case ConfidenceRole:
        return r.confidence;
    case DetectionRole:
        return r.detection;
    case ReviewedRole:
        return r.reviewed;
    case ExcludedRole:
        return r.excluded;
    case ExportedRole:
        return r.exported;
    case RelinkedRole:
        return r.relinked;
    case CompositedRole:
        return r.composited;
    case FinalExportedRole:
        return r.finalExported;
    case CurrentRole:
        return r.current;
    case SelectedRole:
        return r.selected;
    case ScanCellRole:
        return r.scanCell;
    case EditsRole:
        return r.edits;
    case RatingRole:
        return r.rating;
    case PickRole:
        return r.pick;
    case ColorLabelRole:
        return r.colorLabel;
    default:
        return {};
    }
}

QHash<int, QByteArray> ItemListModel::roleNames() const {
    return {{ItemIdRole, "itemId"},         {ScanIdRole, "scanId"},
            {LabelRole, "label"},           {ScanNameRole, "scanName"},
            {FilmTypeRole, "filmType"},     {ThumbRole, "thumb"},
            {ConfidenceRole, "confidence"}, {DetectionRole, "detection"},
            {ReviewedRole, "reviewed"},     {ExcludedRole, "excluded"},
            {ExportedRole, "exported"},     {RelinkedRole, "relinked"},
            {CompositedRole, "composited"}, {FinalExportedRole, "finalExported"},
            {CurrentRole, "current"},       {SelectedRole, "selected"},
            {ScanCellRole, "scanCell"},     {EditsRole, "edits"},
            {RatingRole, "rating"},         {PickRole, "pick"},
            {ColorLabelRole, "colorLabel"}};
}

void ItemListModel::setRows(std::vector<ItemRow> rows) {
    if (updateRowsInPlace(
            *this, rows_, rows,
            [](const ItemRow& a, const ItemRow& b) {
                return a.itemId == b.itemId && a.scanCell == b.scanCell;
            },
            [this](int r) { return index(r); }))
        return;
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
    Q_EMIT countChanged();
}

int ItemListModel::indexOf(const QString& itemId) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].itemId == itemId && !rows_[i].scanCell) return static_cast<int>(i);
    return -1;
}

// ---- library grid (U020) ----------------------------------------------------------------------------------

QVariant LibraryGridModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= static_cast<int>(rows_.size())) return {};
    const LibraryRow& r = rows_[static_cast<size_t>(index.row())];
    switch (role) {
    case IdRole:
        return r.id;
    case ScanIdRole:
        return r.scanId;
    case KindRole:
        return r.kind;
    case TitleRole:
        return r.title;
    case SubtitleRole:
        return r.subtitle;
    case ThumbRole:
        return r.thumb;
    case RatingRole:
        return r.rating;
    case PickRole:
        return r.pick;
    case ColorLabelRole:
        return r.colorLabel;
    case TextLabelsRole:
        return r.textLabels;
    case PrintsRole:
        return r.prints;
    case CurrentRole:
        return r.current;
    case SelectedRole:
        return r.selected;
    case MissingRole:
        return r.missing;
    case ExcludedRole:
        return r.excluded;
    case BadgesRole:
        return r.badges;
    case StatusRole:
        return r.status;
    default:
        return {};
    }
}

QHash<int, QByteArray> LibraryGridModel::roleNames() const {
    return {{IdRole, "entryId"},
            {ScanIdRole, "scanId"},
            {KindRole, "kind"},
            {TitleRole, "title"},
            {SubtitleRole, "subtitle"},
            {ThumbRole, "thumb"},
            {RatingRole, "rating"},
            {PickRole, "pick"},
            {ColorLabelRole, "colorLabel"},
            {TextLabelsRole, "textLabels"},
            {PrintsRole, "prints"},
            {CurrentRole, "current"},
            {SelectedRole, "selected"},
            {MissingRole, "missing"},
            {ExcludedRole, "excluded"},
            {BadgesRole, "badges"},
            {StatusRole, "status"}};
}

void LibraryGridModel::setRows(std::vector<LibraryRow> rows) {
    if (updateRowsInPlace(
            *this, rows_, rows, [](const LibraryRow& a, const LibraryRow& b) { return a.id == b.id; },
            [this](int r) { return index(r); }))
        return;
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
    Q_EMIT countChanged();
}

int LibraryGridModel::indexOf(const QString& id) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].id == id) return static_cast<int>(i);
    return -1;
}

QString LibraryGridModel::idAt(int row) const {
    return row >= 0 && row < static_cast<int>(rows_.size()) ? rows_[static_cast<size_t>(row)].id : QString();
}

QStringList LibraryGridModel::ids() const {
    QStringList out;
    for (const auto& r : rows_)
        out << r.id;
    return out;
}

} // namespace fkapp
