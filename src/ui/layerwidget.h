#pragma once

#include <QHash>
#include <QPair>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>
#include <QVariantMap>
#include <QWidget>
#include <QTreeWidget>
#include <QTableWidget>
#include "document_undo_types.h"

class Document;
class QStackedWidget;
class QSplitter;
class QHBoxLayout;
class QToolButton;
class QMenu;

class LayerWidget : public QWidget
{
    Q_OBJECT
public:
    explicit LayerWidget(Document *doc, QWidget *parent = nullptr);

    enum class ViewMode {
        Tree,
        Table
    };

    ViewMode viewMode() const { return m_viewMode; }
    void setViewMode(ViewMode mode);
    void toggleViewMode();

    // The recap shown above the panel: the totals over all layers. The layer count is the
    // document's, and the title bar shows it beside the title.
    QString summaryText() const { return m_summaryText; }
    // Whether any layer in the tree is expanded, which decides what toggleExpandAll() does.
    bool anyLayerExpanded() const;
    // Collapses every layer if any is open, and opens them all if none is.
    void toggleExpandAll();
    // How many layers (meshes and rasters) are shown, and how many there are: what the eye in the
    // title bar draws.
    std::pair<int, int> layerVisibility() const;
    // The eye's action: shows every layer, or hides every layer when they all are shown.
    void toggleAllVisible();
    // Where, from the panel's left edge, the tree's two narrow columns are centred -- the
    // disclosure arrows and the visibility check marks -- so that the title bar can put its
    // two buttons above them.
    int disclosureArrowCenter() const;
    int visibilityCheckCenter() const;

    // Each layer row of the tree has an opacity slider, beside the stored-state label: it shows
    // and sets the layer's opacity in the active view, which the main window reads and writes
    // through these (opacity 0 to 1; kind Mesh or Raster, index in the document). Without them
    // the rows have no slider.
    void setOpacityAccess(std::function<float(CurrentLayerKind, int)> read,
                          std::function<void(CurrentLayerKind, int, float)> write);
    // Moves the sliders to the values read now, when the active view or an opacity in it
    // changed.
    void refreshOpacities();

signals:
    // Run a filter now, with these parameters, rather than opening its panel: what a layer
    // rename typed into the table has to be, so that it is undoable, shows in the action
    // history and lands in a generated script like any other rename.
    void filterRunRequested(const QString &filterKey, const QString &label, const QVariantMap &parameters);
    void summaryChanged(const QString &text);
    // Emitted when the answer to anyLayerExpanded() may have changed.
    void expansionChanged(bool anyExpanded);
    // Emitted when the answer to layerVisibility() may have changed.
    void layerVisibilityChanged(int shown, int total);
    void filterActionRequested(const QString &filterKey);
    // Save or reload the current mesh, as the File menu does: the panel makes the row current
    // first. They are not filters, so the main window runs them.
    void saveMeshRequested();
    void reloadMeshRequested();
    // Reload with Options... on the current layer, whose format has load options.
    void reloadMeshWithOptionsRequested();

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;
    // Hovering a set's chip previews it: its layers' rows are shaded.
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuild();
    // The line above the panel: how many layers, and the totals over all of them.
    void updateSummary();
    // Posts a rebuild and drops any already posted. Every document signal below asks for
    // the same whole-panel rebuild, so a filter that adds forty layers was queueing forty
    // of them -- each one walking every layer, and each landing after the filter had
    // already reported itself finished.
    void scheduleRebuild();
    void refreshSelectionCounts(int meshIndex);
    void rebuildTree();
    void rebuildTable();
    // Puts the opacity slider on a layer row of a tree, `rightMargin` from its right edge.
    void addOpacitySlider(QTreeWidget *tree, QTreeWidgetItem *item, CurrentLayerKind kind, int index,
                          int rightMargin);
    // Columns track their contents until the user drags one, after which they are the
    // user's and nothing moves them again.
    void makeColumnsResizable(QTableWidget *table, int firstResizable);
    // Lets the user hide and show the listed columns from a right-click on the header,
    // remembered under `settingsKey`; see the definition.
    void makeColumnsOptional(QTableWidget *table, const QString &settingsKey,
                             const QList<QPair<int, QString>> &optional,
                             const QList<int> &hiddenByDefault, const QList<int> &placedAfterName);
    void fitColumnsToContents();
    int kvRoleForColumn(int col) const { return Qt::UserRole + 100 + col; }

    enum class LayerItemKind {
        None,
        Mesh,
        Raster
    };
    struct LayerItemRef {
        LayerItemKind kind = LayerItemKind::None;
        int index = -1;
    };
    LayerItemRef layerRefForItem(QTreeWidgetItem *item) const;
    // The layer under a point given in this widget's own coordinates, in whichever view is
    // showing. Each view hit-tests in its viewport's coordinates, not the panel's, so the
    // point has to be mapped before it means anything.
    LayerItemRef layerRefAt(const QPoint &widgetPos) const;
    void updateCurrentItemVisuals();
    // The row of chips under the layers, one for each of the document's visibility sets and a
    // "+" that makes a new one from what is visible now. The chips are made again when the
    // sets' names change and otherwise only have their highlight brought up to date -- the
    // highlight says which set, if any, is what is on screen.
    void refreshVisibilitySetChips();
    void saveVisibilitySet();
    // The name asked of the user for a new set; empty if they cancel.
    QString askVisibilitySetName();
    // "Add to / Remove from Visibility Set" for a layer's right-click menu.
    void addVisibilitySetActions(QMenu &menu, int meshIndex);
    // Shades the rows of the layers of set `index` (-1 for none), without touching the items.
    void previewVisibilitySet(int index);
    bool isPreviewed(const QModelIndex &index) const;
    void showVisibilitySetMenu(int index, const QPoint &globalPos);
    void savePlaneImage(int rasterIndex, int planeIndex);
    void saveMeshTexture(int meshIndex, int textureIndex);
    // A name typed in the panel is applied by running the rename filter on the layer it was
    // typed on, so the rename is an entry in the action history and in a generated script
    // like any other. An empty or unchanged name puts the old one back.
    void renameLayer(LayerItemRef ref, const QString &typedName);
    // Swaps the name of a texture row for a line editor; finishing it runs Rename Texture.
    void editTextureName(QTreeWidgetItem *textureItem);
    // Runs the filter `filterId` through the main window, as the filter panel would.
    void requestFilterRun(const QString &filterId, const QVariantMap &parameters);
    // Run one of the scalar filters (Set Current, Rename, Remove Scalar) on the scalar of a
    // scalar row, with `parameters` added to its element and name. Taken from the row first:
    // a dialog in between may rebuild the tree.
    struct ScalarRowRef {
        int meshIndex = -1;
        int element = 0;  // MeshScalars::Element
        QString name;
    };
    ScalarRowRef scalarRowRef(QTreeWidgetItem *scalarItem);
    void requestScalarFilterRun(const ScalarRowRef &scalar, const QString &filterId,
                                QVariantMap parameters = {});
    // Opens the in-place editor on the name of mesh `meshIndex`, in whichever view is shown.
    void editMeshName(int meshIndex);
    // Asks for an image file and runs Set Texture from File on that one texture.
    void replaceMeshTexture(int meshIndex, int assetIndex);

private slots:
    void onTreeItemChanged(QTreeWidgetItem *item, int column);
    void onTreeCurrentItemChanged(QTreeWidgetItem *current, QTreeWidgetItem *previous);
    void onMeshTableCellChanged(QTableWidgetItem *item);
    void onRasterTableCellChanged(QTableWidgetItem *item);
    void onMeshTableCurrentItemChanged(QTableWidgetItem *current, QTableWidgetItem *previous);
    void onRasterTableCurrentItemChanged(QTableWidgetItem *current, QTableWidgetItem *previous);

private:
    Document *m_doc;
    bool m_rebuilding = false;
    std::function<float(CurrentLayerKind, int)> m_opacityRead;
    std::function<void(CurrentLayerKind, int, float)> m_opacityWrite;
    // Set once the user drags a column handle, which stops the automatic fitting; the
    // guard tells our own resizes apart from theirs, since the signal does not.
    bool m_columnsUserSized = false;
    bool m_adjustingColumns = false;
    bool m_rebuildPending = false;
    // The stored state each layer's mark showed at the last rebuild, by meshId, so that a
    // selection change rebuilds only when it turns a mark.
    QHash<std::uint64_t, int> m_shownStoredStates;   // Document::StoredState
    ViewMode m_viewMode = ViewMode::Tree;

    QString m_summaryText;
    QStackedWidget *m_stack = nullptr;
    QTreeWidget *m_meshTree = nullptr;
    QTreeWidget *m_rasterTree = nullptr;
    QTableWidget *m_meshTable = nullptr;
    QTableWidget *m_rasterTable = nullptr;
    QHBoxLayout *m_chipsLayout = nullptr;
    QList<QToolButton *> m_chips;
    QStringList m_chipNames;
    std::vector<std::uint64_t> m_previewMeshIds;
};
