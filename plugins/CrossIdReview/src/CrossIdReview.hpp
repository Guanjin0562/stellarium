/*
 * CrossIdReview - generic cross-identification review plugin (local addition)
 *
 * Imports a plain-text mapping file:
 *     target number | HIP/Gaia StarId | key type | note        (legacy 4-column)
 *     target number | HIP n / Gaia n  | note                   (3-column)
 * Steps through entries, centres the star by its HIP/Gaia id, lets the user
 * overwrite a wrong id with the currently selected star, and saves the file.
 */

#ifndef CROSSIDREVIEW_HPP
#define CROSSIDREVIEW_HPP

#include "StelModule.hpp"
#include <QEvent>
#include <QString>
#include <QStringList>
#include <QVector>

class CrossIdReviewDialog;
class StelButton;
class QKeyEvent;

struct CrossIdReviewEntry
{
	QString target;        // display form, e.g. "GC 14857"
	QString targetRaw;     // first column of the source file
	qlonglong starId = 0;  // HIP number or Gaia DR3 source_id
	bool hasStarId = false;
	QString keyType;       // "HIP" or "Gaia"
	int comp = 0;          // component id: 0 = whole system, 1 = A, 2 = B, ...
	int compCol = -1;      // column holding the component letter, -1 when the file has none
	QString note;
	QStringList fields;    // original columns, written back on save
	QString separator = QLatin1String("|");
	bool modified = false;
};

class CrossIdReview : public StelModule
{
	Q_OBJECT

public:
	CrossIdReview();
	~CrossIdReview() override;

	void init() override;
	void deinit() override;
	double getCallOrder(StelModuleActionName actionName) const override;
	bool configureGui(bool show) override;

	// Read-only access used by the dialog.
	int entryCount() const { return entries.size(); }
	int currentIndexValue() const { return currentIndex; }
	QString currentTarget() const;
	QString currentMapping() const;
	QString currentKeyType() const;
	QString currentNote() const;
	QString currentStarName() const;
	QString filePath() const { return listPath; }
	bool hasUnsavedChanges() const;
	bool hotkeysOverridden() const { return overrideHotkeys; }
	//! True when pressing R writes the component letter as well (HIP 482 B).
	bool writeComponentEnabled() const { return writeComponent; }

public slots:
	void showDialog();
	void toggleDialog();
	void nextEntry();
	void prevEntry();
	void gotoCurrent();
	void copyCurrentStarId();
	void assignSelectedStar();
	//! Overwrite the current entry with the selected star, always without a component.
	void assignSelectedStarPlain();
	//! Turn the "write component" behaviour on/off (persisted in the config).
	void setWriteComponent(bool enabled);
	void toggleWriteComponent();
	void saveFile();
	void reloadFile();
	void importFile(const QString& path);
	void setHotkeysOverridden(bool enabled);
	void onDialogVisibility(bool visible);

signals:
	void entriesChanged();
	void currentChanged();

protected:
	bool eventFilter(QObject* obj, QEvent* ev) override;

private:
	void loadList();
	void applyCurrent(bool recenter);
	void updateEventFilter();
	void setMessage(const QString& msg);
	void assignSelectedStarImpl(bool withComponent);
	QString starIdToString(const CrossIdReviewEntry& e) const;
	QString starIdWithComponent(const CrossIdReviewEntry& e) const;
	bool selectedStarKey(qlonglong& id, QString& type, int& comp) const;

	QVector<CrossIdReviewEntry> entries;
	QStringList headerLines;   // 数据行之前的注释/空行，保存时写回开头
	QStringList archiveLines;  // 数据行之后的存档区（以 # 开头），原样保留
	QStringList pendingChanges;// 本次会话新增的改动记录，保存时追加到存档区
	bool archiveHeaderFound = false;
	int currentIndex = -1;
	bool overrideHotkeys = true;
	bool writeComponent = true;   // R 写入时是否带分量（HIP 482 B）
	QString listPath;
	QString targetPrefix;
	QString lastMessage;
	qint64 lastMessageTime = 0;
	CrossIdReviewDialog* dialog = nullptr;
	StelButton* toolbarButton = nullptr;
};

#include <QObject>
#include "StelPluginInterface.hpp"

class CrossIdReviewStelPluginInterface : public QObject, public StelPluginInterface
{
	Q_OBJECT
	Q_PLUGIN_METADATA(IID StelPluginInterface_iid)
	Q_INTERFACES(StelPluginInterface)
public:
	StelModule* getStelModule() const override;
	StelPluginInfo getPluginInfo() const override;
	QObjectList getExtensionList() const override { return QObjectList(); }
};

#endif /* CROSSIDREVIEW_HPP */
