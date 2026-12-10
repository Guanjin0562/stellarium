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
#include <QSpinBox>
#include <QVBoxLayout>

CrossIdReviewDialog::CrossIdReviewDialog(CrossIdReview* plugin)
	: StelDialog("CrossIdReviewDialog")
	, plugin(plugin)
	, fileEdit(nullptr)
	, catalogEdit(nullptr)
	, catalogInfo(nullptr)
	, progressLabel(nullptr)
	, jumpSpin(nullptr)
	, targetLabel(nullptr)
	, mappingLabel(nullptr)
	, nameLabel(nullptr)
	, noteLabel(nullptr)
	, messageLabel(nullptr)
	, statusLabel(nullptr)
	, hintLabel(nullptr)
	, assignButton(nullptr)
	, saveButton(nullptr)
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
	fileEdit->setPlaceholderText(QStringLiteral("（未设置）留空则核查坐标星表"));
	fileLayout->addWidget(fileEdit, 1);
	QPushButton* importButton = new QPushButton("导入…");
	QPushButton* clearMappingButton = new QPushButton("清除");
	fileLayout->addWidget(importButton);
	fileLayout->addWidget(clearMappingButton);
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

	QHBoxLayout* progressLayout = new QHBoxLayout();
	progressLabel = new QLabel();
	progressLayout->addWidget(progressLabel, 1);
	progressLayout->addWidget(new QLabel(QStringLiteral("跳到第几条:")));
	jumpSpin = new QSpinBox();
	jumpSpin->setRange(1, 1);
	jumpSpin->setToolTip(QStringLiteral("输入条数后按回车，或点“跳转”"));
	progressLayout->addWidget(jumpSpin);
	QPushButton* jumpButton = new QPushButton(QStringLiteral("跳转"));
	progressLayout->addWidget(jumpButton);
	mainLayout->addLayout(progressLayout);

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
	assignButton = new QPushButton("用选中星覆盖/填入 (R)");
	saveButton = new QPushButton("保存 (Ctrl+S)");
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

	// 用法默认折叠，避免占掉大半个窗口。
	QPushButton* helpButton = new QPushButton(QStringLiteral("▸ 用法与快捷键"));
	helpButton->setCheckable(true);
	helpButton->setToolTip(QStringLiteral("展开/收起用法说明"));
	mainLayout->addWidget(helpButton);
	hintLabel = new QLabel(
		"映射模式：导入「目标编号 | HIP/Gaia 主键 | 键类型 | 分量 | 备注」映射表（| 或 Tab 分隔），"
		"也支持带表头的 CSV。分量列可空或 A/B/C…；双星共用 HIP 时靠它区分。\n"
		"仅坐标星表模式：映射文件留空、只选坐标星表，则逐条核查星表里所有条目的 HIP；只读，不会写回文件。\n"
		"发现映射错误时，先在星空点选正确恒星，再按 R 覆盖（G 临时不带分量，T 切换开关），Ctrl+S 保存。\n"
		"坐标星表可用于主键为空时按书上坐标定位；X 随时跳到星表坐标。\n"
		"快捷键：W/A 上一条，S/D 下一条，F 居中，C 复制主键，L 重载，O 显示/隐藏窗口。"
		"关闭窗口自动释放单键；Ctrl+Shift+K 或工具栏按钮可重新打开。");
	hintLabel->setWordWrap(true);
	hintLabel->setVisible(false);
	mainLayout->addWidget(hintLabel);

	connect(importButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onImport);
	connect(clearMappingButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onClearMapping);
	connect(pickCatalogButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onPickCatalog);
	connect(clearCatalogButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onClearCatalog);
	connect(gotoCatButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onGotoCatalog);
	connect(saveButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onSave);
	connect(reloadButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onReload);
	connect(jumpButton, &QPushButton::clicked, this, &CrossIdReviewDialog::onJumpToEntry);
	connect(jumpSpin, &QSpinBox::editingFinished, this, &CrossIdReviewDialog::onJumpToEntry);
	connect(helpButton, &QPushButton::toggled, this, &CrossIdReviewDialog::onHelpToggled);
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

	const bool catalogMode = plugin->catalogOnlyMode();
	if (catalogEdit && catalogInfo)
	{
		const QString cat = plugin->fallbackCatalogPath();
		catalogEdit->setText(cat);
		const int n = plugin->fallbackCatalogCount();
		const QString ep = plugin->fallbackCatalogEpoch();
		if (cat.isEmpty())
			catalogInfo->setText("坐标星表未设置：没有主键的条目视角不动（按 X 无反应）。");
		else if (catalogMode)
			catalogInfo->setText(plugin->catalogModeInfo());
		else if (n <= 0)
			catalogInfo->setText(QString("坐标星表读取失败或为空：%1").arg(cat));
		else
			catalogInfo->setText(QString("已索引 %1 个目标%2；当前条目%3。")
				.arg(n)
				.arg(ep.isEmpty() ? QString() : QString("，历元 %1").arg(ep))
				.arg(plugin->currentHasFallbackPosition() ? "在星表中有坐标" : "不在星表中"));
	}
	progressLabel->setText(QString("进度: %1 / %2")
	                       .arg(plugin->entryCount() > 0 ? plugin->currentIndexValue() + 1 : 0)
	                       .arg(plugin->entryCount()));
	if (jumpSpin)
	{
		const QSignalBlocker block(jumpSpin);
		jumpSpin->setRange(1, qMax(1, plugin->entryCount()));
		jumpSpin->setValue(qMax(1, plugin->currentIndexValue() + 1));
	}
	targetLabel->setText(plugin->currentTarget());
	const QString mapping = plugin->currentMapping();
	mappingLabel->setText(mapping.isEmpty()
	                      ? (catalogMode ? QStringLiteral("(无 HIP)")
	                                     : QStringLiteral("(空) — 已跳到星表坐标；选中该星后按 R 填入"))
	                      : QString("%1 %2").arg(plugin->currentKeyType(), mapping));
	nameLabel->setText(plugin->currentStarName());
	noteLabel->setText(plugin->currentNote());
	statusLabel->setText(catalogMode
		? QStringLiteral("仅坐标星表模式（只读）· 不修改星表文件")
		: QString("%1 · 写入模式：%2")
			.arg(plugin->hasUnsavedChanges() ? "有未保存的修改，按 Ctrl+S 保存" : "无未保存修改",
			     plugin->writeComponentEnabled() ? "带分量（T 切换）" : "不带分量（T 切换）"));
	if (assignButton)
		assignButton->setEnabled(!catalogMode && plugin->entryCount() > 0);
	if (saveButton)
		saveButton->setEnabled(!catalogMode && plugin->entryCount() > 0);
	if (jumpSpin)
		jumpSpin->setEnabled(plugin->entryCount() > 0);
	if (componentBox)
		componentBox->setEnabled(!catalogMode);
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

void CrossIdReviewDialog::onClearMapping()
{
	plugin->clearMappingFile();
	refresh();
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

void CrossIdReviewDialog::onJumpToEntry()
{
	if (!jumpSpin || !plugin)
		return;
	// 窗口刚打开时 refresh() 会把 spin 同步成当前条，editingFinished 不应重复居中。
	if (jumpSpin->value() == plugin->currentIndexValue() + 1)
		return;
	plugin->gotoEntry(jumpSpin->value() - 1);
	refresh();
}

void CrossIdReviewDialog::onHelpToggled(bool checked)
{
	if (hintLabel)
		hintLabel->setVisible(checked);
	if (auto* button = qobject_cast<QPushButton*>(sender()))
		button->setText(checked ? QStringLiteral("▾ 用法与快捷键")
		                        : QStringLiteral("▸ 用法与快捷键"));
}
