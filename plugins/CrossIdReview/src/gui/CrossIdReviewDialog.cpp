#include "CrossIdReviewDialog.hpp"
#include "CrossIdReview.hpp"

#include "Dialog.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

CrossIdReviewDialog::CrossIdReviewDialog(CrossIdReview* plugin)
	: StelDialog("CrossIdReviewDialog")
	, plugin(plugin)
	, fileEdit(nullptr)
	, catalogEdit(nullptr)
	, catalogInfo(nullptr)
	, progressLabel(nullptr)
	, targetLabel(nullptr)
	, mappingLabel(nullptr)
	, nameLabel(nullptr)
	, noteLabel(nullptr)
	, messageLabel(nullptr)
	, statusLabel(nullptr)
	, hotkeysBox(nullptr)
	, componentBox(nullptr)
{
}

CrossIdReviewDialog::~CrossIdReviewDialog()
{
}

bool CrossIdReviewDialog::containsWidget(QWidget* w) const
{
	return w && dialog && (w == dialog || dialog->isAncestorOf(w));
}

void CrossIdReviewDialog::retranslate()
{
	// Labels are set in createDialogContent(); no runtime translation needed.
}

void CrossIdReviewDialog::setVisible(bool visible)
{
	StelDialog::setVisible(visible);
	// StelDialog's CustomProxy dims a window to 40% on WindowDeactivate.
	// This review window must stay fully readable while the sky has focus.
	if (visible && proxy)
	{
		proxy->installEventFilter(this);
		if (dialog)
			dialog->setWindowOpacity(1.0);
	}
}

bool CrossIdReviewDialog::eventFilter(QObject* obj, QEvent* ev)
{
	if (obj == proxy && ev->type() == QEvent::WindowDeactivate)
	{
		if (dialog)
			dialog->setWindowOpacity(1.0);
		ev->accept();
		return true;   // block CustomProxy's 0.4 opacity
	}
	return QObject::eventFilter(obj, ev);
}

void CrossIdReviewDialog::createDialogContent()
{
	QVBoxLayout* mainLayout = new QVBoxLayout(dialog);

	CrossIdReviewTitleBar* titleBar = new CrossIdReviewTitleBar(dialog);
	titleBar->setTitle("Cross-ID 映射核查");
	mainLayout->addWidget(titleBar);
	connect(titleBar, &TitleBar::closeClicked, this, &StelDialog::close);
	connect(titleBar, SIGNAL(movedTo(QPoint)), this, SLOT(handleMovedTo(QPoint)));

	// File selection
	QHBoxLayout* fileLayout = new QHBoxLayout();
	fileLayout->addWidget(new QLabel("映射文件:"));
	fileEdit = new QLineEdit();
	fileEdit->setReadOnly(true);
	fileLayout->addWidget(fileEdit, 1);
	QPushButton* importButton = new QPushButton("导入…");
	fileLayout->addWidget(importButton);
	mainLayout->addLayout(fileLayout);

	// 坐标星表：没有 HIP/Gaia 主键的条目靠它定位
	QHBoxLayout* catLayout = new QHBoxLayout();
	catLayout->addWidget(new QLabel("坐标星表:"));
	catalogEdit = new QLineEdit();
	catalogEdit->setReadOnly(true);
	catalogEdit->setPlaceholderText("（未设置）没有主键的条目将保持视角不动");
	catLayout->addWidget(catalogEdit, 1);
	QPushButton* pickCatalogButton = new QPushButton("浏览…");
	QPushButton* clearCatalogButton = new QPushButton("清除");
	catLayout->addWidget(pickCatalogButton);
	catLayout->addWidget(clearCatalogButton);
	mainLayout->addLayout(catLayout);

	catalogInfo = new QLabel();
	catalogInfo->setWordWrap(true);
	mainLayout->addWidget(catalogInfo);

	progressLabel = new QLabel();
	mainLayout->addWidget(progressLabel);

	// Current entry
	QGridLayout* info = new QGridLayout();
	info->addWidget(new QLabel("目标编号:"), 0, 0);
	targetLabel = new QLabel();
	QFont targetFont = targetLabel->font();
	targetFont.setPixelSize(30);
	targetFont.setBold(true);
	targetLabel->setFont(targetFont);
	targetLabel->setAlignment(Qt::AlignCenter);
	targetLabel->setMinimumHeight(46);
	targetLabel->setStyleSheet(QStringLiteral(
		"color:#ffcc33; background:rgba(12,20,36,0.75); border:1px solid #ffcc33;"
		"border-radius:6px; padding:2px 8px;"));
	info->addWidget(targetLabel, 0, 1);
	info->addWidget(new QLabel("当前映射:"), 1, 0);
	mappingLabel = new QLabel();
	info->addWidget(mappingLabel, 1, 1);
	info->addWidget(new QLabel("当前星名:"), 2, 0);
	nameLabel = new QLabel();
	info->addWidget(nameLabel, 2, 1);
	info->addWidget(new QLabel("备注:"), 3, 0);
	noteLabel = new QLabel();
	noteLabel->setWordWrap(true);
	info->addWidget(noteLabel, 3, 1);
	info->addWidget(new QLabel("状态:"), 4, 0);
	statusLabel = new QLabel();
	statusLabel->setWordWrap(true);
	info->addWidget(statusLabel, 4, 1);
	info->addWidget(new QLabel("定位:"), 5, 0);
	messageLabel = new QLabel();
	messageLabel->setWordWrap(true);
	messageLabel->setStyleSheet(QStringLiteral("color:#9fd2ff;"));
	info->addWidget(messageLabel, 5, 1);
	mainLayout->addLayout(info);

	// Actions
	QHBoxLayout* navLayout = new QHBoxLayout();
	QPushButton* prevButton = new QPushButton("上一条 (W/A)");
	QPushButton* nextButton = new QPushButton("下一条 (S/D)");
	QPushButton* gotoButton = new QPushButton("居中 (F)");
	QPushButton* gotoCatButton = new QPushButton("星表坐标 (X)");
	navLayout->addWidget(prevButton);
	navLayout->addWidget(nextButton);
	navLayout->addWidget(gotoButton);
	navLayout->addWidget(gotoCatButton);
	mainLayout->addLayout(navLayout);

	QHBoxLayout* editLayout = new QHBoxLayout();
	QPushButton* copyButton = new QPushButton("复制主键 (C)");
	QPushButton* assignButton = new QPushButton("用选中星覆盖/填入 (R)");
	QPushButton* saveButton = new QPushButton("保存 (Ctrl+S)");
	QPushButton* reloadButton = new QPushButton("重载 (L)");
	editLayout->addWidget(copyButton);
	editLayout->addWidget(assignButton);
	editLayout->addWidget(saveButton);
	editLayout->addWidget(reloadButton);
	mainLayout->addLayout(editLayout);

	hotkeysBox = new QCheckBox("接管单键快捷键（仅窗口打开时生效；关闭窗口自动释放，取消勾选则永久恢复原快捷键）");
	hotkeysBox->setChecked(plugin->hotkeysOverridden());
	mainLayout->addWidget(hotkeysBox);

	componentBox = new QCheckBox("按 R 时写入分量（如 HIP 482 B）；取消勾选则只写 HIP 号，整颗恒星的各分量都会显示（T 键切换）");
	componentBox->setChecked(plugin->writeComponentEnabled());
	mainLayout->addWidget(componentBox);

	QLabel* hint = new QLabel(
		"用法：导入「目标编号 | HIP/Gaia 主键 | 键类型 | 分量 | 备注」映射表（| 或 Tab 分隔）；"
		"也支持带表头的 CSV（自动按列名识别，列顺序不限）。\n"
		"分量列可空（整颗/主星）或 A/B/C…；双星两分量共用同一 HIP 时，靠它区分是改哪一颗。\n"
		"插件按主键逐条居中，星名显示在本窗口。\n"
		"发现对应错误时，先在星空里点选正确的恒星，再按 R 覆盖当前条目：\n"
		"  · 开关勾选「写入分量」→ 写成 HIP 482 B，只挂在该分量上（Gaia 键自动忽略分量）；\n"
		"  · 开关取消 → 只写 HIP 482，整颗恒星的每个分量都会显示这个编号；\n"
		"  · 临时想不带分量：按 G，只对当前条目生效，不改开关。T 键切换开关。\n"
		"主键为空的条目：若已设「坐标星表」，自动跳到该编号的书上位置；否则视角不动，"
		"手动找到星并选中后按 R 即可填入。最后按 Ctrl+S 保存。\n"
		"若在主键为空（或主键在本地星表里查不到）时也想先跳到该编号该在的位置，"
		"用上面的「坐标星表」选一份 starcatalog JSON（如 Western_catalogs/Boss1900_calibrated.json）："
		"插件按 SearchDialog 导入星表的同一套规则解析 x/y 与 epoch，把视角标定到该坐标；"
		"随时按 X 可退回该编号的星表坐标。\n"
		"单键定义：W/A 上一条，S/D 下一条，F 重新居中当前条，C 复制当前条目主键，"
		"R 按开关覆盖/填入，G 不带分量填入，T 切换带不带分量，X 跳到星表坐标，L 重载文件，O 显示/隐藏本窗口。\n"
		"关闭窗口会自动释放这些单键；重新打开请用 Ctrl+Shift+K 或工具栏按钮。\n"
		"每次保存都会把你改过的条目追加到文件末尾的「修改存档」区（# 开头，读取时忽略），便于回溯。");
	hint->setWordWrap(true);
	mainLayout->addWidget(hint);

	connect(importButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onImport);
	connect(pickCatalogButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onPickCatalog);
	connect(clearCatalogButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onClearCatalog);
	connect(gotoCatButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onGotoCatalog);
	connect(saveButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onSave);
	connect(reloadButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onReload);
	connect(prevButton, &QPushButton::clicked, plugin, &CrossIdReview::prevEntry);
	connect(nextButton, &QPushButton::clicked, plugin, &CrossIdReview::nextEntry);
	connect(gotoButton, &QPushButton::clicked, plugin, &CrossIdReview::gotoCurrent);
	connect(copyButton, &QPushButton::clicked, plugin, &CrossIdReview::copyCurrentStarId);
	connect(assignButton, &QPushButton::clicked, plugin, &CrossIdReview::assignSelectedStar);
	connect(hotkeysBox, &QCheckBox::toggled, this, &CrossIdReviewDialog::onHotkeysToggled);
	connect(componentBox, &QCheckBox::toggled, this, &CrossIdReviewDialog::onComponentToggled);

	refresh();
}

void CrossIdReviewDialog::refresh()
{
	if (!fileEdit || !plugin)
		return;

	const QString path = plugin->filePath();
	fileEdit->setText(path);

	if (catalogEdit && catalogInfo)
	{
		const QString cat = plugin->fallbackCatalogPath();
		catalogEdit->setText(cat);
		const int n = plugin->fallbackCatalogCount();
		const QString ep = plugin->fallbackCatalogEpoch();
		if (cat.isEmpty())
			catalogInfo->setText("坐标星表未设置：没有主键的条目视角不动（按 X 无反应）。");
		else if (n <= 0)
			catalogInfo->setText(QString("坐标星表读取失败或为空：%1").arg(cat));
		else
			catalogInfo->setText(QString("已索引 %1 个目标%2；当前条目%3。")
				.arg(n)
				.arg(ep.isEmpty() ? QString() : QString("，历元 %1").arg(ep))
				.arg(plugin->currentHasFallbackPosition() ? "在星表中有坐标" : "不在星表中"));
	}
	progressLabel->setText(QString("进度: %1 / %2")
	                       .arg(plugin->currentIndexValue() + 1)
	                       .arg(plugin->entryCount()));
	targetLabel->setText(plugin->currentTarget());
	const QString mapping = plugin->currentMapping();
	mappingLabel->setText(mapping.isEmpty()
	                      ? QString("(空) — 已跳到星表坐标；选中该星后按 R 填入")
	                      : QString("%1 %2").arg(plugin->currentKeyType(), mapping));
	nameLabel->setText(plugin->currentStarName());
	noteLabel->setText(plugin->currentNote());
	statusLabel->setText(QString("%1 · 写入模式：%2")
		.arg(plugin->hasUnsavedChanges() ? "有未保存的修改，按 Ctrl+S 保存" : "无未保存修改",
		     plugin->writeComponentEnabled() ? "带分量（T 切换）" : "不带分量（T 切换）"));
	if (messageLabel)
		messageLabel->setText(plugin->lastStatusMessage());
	if (hotkeysBox)
		hotkeysBox->setChecked(plugin->hotkeysOverridden());
	if (componentBox)
	{
		// 按 T 切换时同步勾选状态，避免重复触发 toggled。
		const QSignalBlocker block(componentBox);
		componentBox->setChecked(plugin->writeComponentEnabled());
	}
}

void CrossIdReviewDialog::onImport()
{
	QString startDir = QFileInfo(plugin->filePath()).absolutePath();
	if (startDir.isEmpty() || !QDir(startDir).exists())
		startDir = QDir::homePath();
	const QString path = QFileDialog::getOpenFileName(
		dialog, "导入 HIP/Gaia 映射文件", startDir,
		"文本文件 (*.txt *.tsv *.csv);;所有文件 (*)");
	if (!path.isEmpty())
	{
		plugin->importFile(path);
		refresh();
	}
}

void CrossIdReviewDialog::onSave()
{
	plugin->saveFile();
	refresh();
}

void CrossIdReviewDialog::onReload()
{
	plugin->reloadFile();
	refresh();
}

void CrossIdReviewDialog::onHotkeysToggled(bool enabled)
{
	plugin->setHotkeysOverridden(enabled);
}

void CrossIdReviewDialog::onComponentToggled(bool enabled)
{
	plugin->setWriteComponent(enabled);
}

void CrossIdReviewDialog::onPickCatalog()
{
	QString startDir = plugin->fallbackCatalogPath();
	if (!startDir.isEmpty())
		startDir = QFileInfo(startDir).absolutePath();
	if (startDir.isEmpty() || !QDir(startDir).exists())
	{
		// 默认落到 starcatalog 目录：正式版与 exe 同级，调试版在源码树里
		const QString appPath = QCoreApplication::applicationDirPath();
		const QStringList cands = {appPath + "/starcatalog",
		                           appPath + "/../../../../starcatalog"};
		for (const QString& c : cands)
		{
			if (QDir(c).exists())
			{
				startDir = c;
				break;
			}
		}
	}
	if (startDir.isEmpty() || !QDir(startDir).exists())
		startDir = QDir::homePath();

	const QString path = QFileDialog::getOpenFileName(
		dialog, "选择坐标星表（starcatalog JSON）", startDir,
		"星表 JSON (*.json);;所有文件 (*)");
	if (path.isEmpty())
		return;
	plugin->setFallbackCatalog(path);
	// 设好之后立刻把当前条目标定过去，省得再按一次 X
	plugin->gotoCatalogPosition();
	refresh();
}

void CrossIdReviewDialog::onClearCatalog()
{
	plugin->clearFallbackCatalog();
	refresh();
}

void CrossIdReviewDialog::onGotoCatalog()
{
	plugin->gotoCatalogPosition();
	refresh();
}
