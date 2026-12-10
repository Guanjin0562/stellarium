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
#include "VecMath.hpp"
#include <QEvent>
#include <QHash>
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
	// 仅坐标星表模式：一条数据可能带多个 HIP，全部显示，但只按第一个居中。
	bool catalogEntry = false;
	QStringList hipIds;
	QString catalogTable;
};

class CrossIdReview : public StelModule
{
	Q_OBJECT
	// 供 actionShow_CrossIdReview 使用：动作据此变成可勾选，工具栏按钮才能
	// 跟着窗口状态走（而不是每点一下自己翻转一次）。
	Q_PROPERTY(bool dialogVisible READ isDialogVisible WRITE setDialogVisible NOTIFY dialogVisibleChanged)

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
	//! 最近一次操作的结果说明（定位成功/未找到等），给窗口显示用。
	QString lastStatusMessage() const { return lastMessage; }
	QString filePath() const { return listPath; }
	//! 工具栏按钮状态对应窗口是否可见。
	bool isDialogVisible() const;
	//! 映射文件为空时进入「仅坐标星表」模式（只读）。
	bool catalogOnlyMode() const { return catalogOnly; }
	QString catalogModeInfo() const;
	bool hasUnsavedChanges() const;
	bool hotkeysOverridden() const { return overrideHotkeys; }
	//! True when pressing R writes the component letter as well (HIP 482 B).
	bool writeComponentEnabled() const { return writeComponent; }

	// ---- 坐标星表（用于没有 HIP/Gaia 主键的条目标定位置） ----
	//! 路径显示用；空串表示未设置。
	QString fallbackCatalogPath() const { return fallbackPath; }
	//! 已索引的目标个数（首次调用会触发载入）。
	int fallbackCatalogCount();
	//! 星表历元标签，例如 "J1900.0"；无历元时为空。
	QString fallbackCatalogEpoch();
	//! 当前条目能否在坐标星表里找到位置。
	bool currentHasFallbackPosition();

public slots:
	void showDialog();
	void toggleDialog();
	//! 供 StelAction（可勾选）调用，确保 Ctrl+Shift+K / 按钮与窗口状态一致。
	void setDialogVisible(bool visible);
	//! 直接跳到第 @p index 条（0 基），越界时夹到首尾。
	void gotoEntry(int index);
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
	//! 清空映射文件路径；若已设坐标星表则转入仅坐标星表模式。
	void clearMappingFile();
	void setHotkeysOverridden(bool enabled);
	void onDialogVisibility(bool visible);
	//! 设置并立即索引一份坐标星表（starcatalog 那种 JSON）。
	bool setFallbackCatalog(const QString& path);
	void clearFallbackCatalog();
	//! 把视角移到当前条目的星表坐标（X 键 / 按钮），不看有没有主键。
	void gotoCatalogPosition();

signals:
	void entriesChanged();
	void currentChanged();
	void dialogVisibleChanged(bool visible);

protected:
	bool eventFilter(QObject* obj, QEvent* ev) override;

private:
	void loadList();
	//! 映射文件为空时，从坐标星表 JSON 的所有数据表构建只读条目。
	void loadCatalogEntries();
	//! 两种模式共用的收尾：恢复上次位置并通知窗口刷新。
	void finishLoad();
	void applyCurrent(bool recenter);
	void persistCurrentIndex();
	int restoreCurrentIndex() const;
	void updateEventFilter();
	void setMessage(const QString& msg);
	void assignSelectedStarImpl(bool withComponent);
	QString starIdToString(const CrossIdReviewEntry& e) const;
	QString starIdWithComponent(const CrossIdReviewEntry& e) const;
	bool selectedStarKey(qlonglong& id, QString& type, int& comp) const;
	//! 第一次需要时按 fallbackPath 载入索引。
	bool ensureFallback();
	//! 当前条目在坐标星表里的位置（J2000 单位向量），找不到返回 false。
	bool currentFallbackPosition(Vec3d& pos) const;
	//! 把视角瞬间挪到 J2000 方向 @p pos。
	void centerOnJ2000(const Vec3d& pos);
	QString fallbackPosText(const Vec3d& pos) const;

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

	// ---- 坐标星表 ----
	QHash<QString, Vec3d> fallbackPos;   // 归一化目标名 -> J2000 单位向量
	QHash<QString, QString> fallbackText; // 归一化目标名 -> 星表原始 "RA Dec" 文本
	QString fallbackPath;                // 用户选的 JSON 路径
	QString fallbackEpoch;               // 星表历元标签，如 "J1900.0"
	bool fallbackLoaded = false;
	bool fallbackValid = false;
	//! 映射文件为空、改为逐条核查坐标星表里的 HIP。
	bool catalogOnly = false;
	//! 第一次打开窗口时才开始核查（启动阶段只加载数据，不选星、不动视角）。
	bool reviewStarted = false;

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
