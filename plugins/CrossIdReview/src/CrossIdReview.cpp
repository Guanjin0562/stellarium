/*
 * CrossIdReview - generic cross-identification review plugin (local addition)
 */
#include "CrossIdReview.hpp"
#include "gui/CrossIdReviewDialog.hpp"

#include "StelApp.hpp"
#include "StelCore.hpp"
#include "StelFileMgr.hpp"
#include "StelGui.hpp"
#include "StelGuiItems.hpp"
#include "StelObject.hpp"
#include "StelObjectMgr.hpp"
#include "StelMovementMgr.hpp"
#include "StelTranslator.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSettings>
#include <QTextStream>

StelModule* CrossIdReviewStelPluginInterface::getStelModule() const
{
	return new CrossIdReview();
}

StelPluginInfo CrossIdReviewStelPluginInterface::getPluginInfo() const
{
	StelPluginInfo info;
	info.id = "CrossIdReview";
	info.displayedName = "Cross-ID Review";
	info.authors = "local";
	info.contact = "";
	info.description = "Import a HIP/Gaia to catalogue-number mapping, step through it, centre each star, "
	                   "overwrite wrong ids from the selected star and save the file.";
	return info;
}

CrossIdReview::CrossIdReview()
{
	setObjectName("CrossIdReview");
}

CrossIdReview::~CrossIdReview()
{
}

double CrossIdReview::getCallOrder(StelModuleActionName actionName) const
{
	if (actionName == StelModule::ActionDraw)
		return 1000.0;
	return 0.0;
}

void CrossIdReview::init()
{
	QSettings* settings = StelApp::getInstance().getSettings();
	listPath = settings->value("CrossIdReview/list_path", "stars/hip_gaia3/gc_review_list.txt").toString();
	targetPrefix = settings->value("CrossIdReview/target_prefix", "GC").toString();
	overrideHotkeys = settings->value("CrossIdReview/override_hotkeys", true).toBool();
	writeComponent = settings->value("CrossIdReview/write_component", true).toBool();

	addAction("actionShow_CrossIdReview", N_("Cross-ID Review"), N_("Show/hide review window"),
	          this, [this]() { toggleDialog(); }, "Ctrl+Shift+K");

	// Obvious on/off control: a toolbar button in the plugins group.
	StelGui* gui = dynamic_cast<StelGui*>(StelApp::getInstance().getGui());
	if (gui)
	{
		const QPixmap on(":/graphicGui/btConstellationLabels-on.png");
		const QPixmap off(":/graphicGui/btConstellationLabels-off.png");
		const QPixmap glow(":/graphicGui/miscGlow32x32.png");
		if (!on.isNull() && !off.isNull())
		{
			toolbarButton = new StelButton(nullptr, on, off, QPixmap(), glow,
			                               "actionShow_CrossIdReview", false, false);
			toolbarButton->setToolTip("Cross-ID Review 映射核查：显示/隐藏窗口");
			gui->getButtonBar()->addButton(toolbarButton, "065-pluginsGroup");
		}
	}

	dialog = new CrossIdReviewDialog(this);
	connect(dialog, &StelDialog::visibleChanged, this, &CrossIdReview::onDialogVisibility);
	connect(this, &CrossIdReview::entriesChanged, dialog, [this]() { dialog->refresh(); });
	connect(this, &CrossIdReview::currentChanged, dialog, [this]() { dialog->refresh(); });

	loadList();
	if (!entries.isEmpty())
		applyCurrent(false);

	updateEventFilter();
}

// ---------------------------------------------------------------------------
// The single-key shortcuts are only intercepted while the review window is
// visible. Closing the window releases them back to Stellarium immediately.
// ---------------------------------------------------------------------------
void CrossIdReview::updateEventFilter()
{
	const bool shouldOverride = overrideHotkeys && dialog && dialog->visible();
	if (shouldOverride)
		qApp->installEventFilter(this);
	else
		qApp->removeEventFilter(this);
}

void CrossIdReview::deinit()
{
	qApp->removeEventFilter(this);
	if (toolbarButton)
	{
		delete toolbarButton;
		toolbarButton = nullptr;
	}
	if (dialog)
	{
		delete dialog;
		dialog = nullptr;
	}
}

bool CrossIdReview::configureGui(bool show)
{
	if (show)
		toggleDialog();
	return true;
}

void CrossIdReview::showDialog()
{
	if (!dialog)
		return;
	dialog->setVisible(true);
	dialog->refresh();
}

void CrossIdReview::toggleDialog()
{
	if (!dialog)
		return;
	if (dialog->visible())
		dialog->close();
	else
		showDialog();
}

void CrossIdReview::setMessage(const QString& msg)
{
	lastMessage = msg;
	lastMessageTime = QDateTime::currentMSecsSinceEpoch();
	qInfo() << "[CrossIdReview]" << msg;
}

// Component id <-> catalogue letter: 1 = A, 2 = B, ... 0 = whole system.
// A HIP number identifies a system, so a double star needs the letter to say
// which member a catalogue number belongs to.
static QString crossIdCompLetter(int comp)
{
	if (comp <= 0 || comp > 26)
		return QString();
	return QString(QChar(QLatin1Char('A').unicode() + comp - 1));
}

static int crossIdCompFromText(const QString& text)
{
	const QString t = text.trimmed().toUpper();
	if (t.isEmpty())
		return 0;
	const QChar c = t.at(0);
	if (c >= QLatin1Char('A') && c <= QLatin1Char('Z'))
		return c.unicode() - QLatin1Char('A').unicode() + 1;
	bool ok = false;
	const int n = t.left(2).toInt(&ok);
	return (ok && n > 0 && n <= 26) ? n : 0;
}

// A component cell holds "" / "A".."Z" / "0".."26"; anything else is a note that
// happens to sit in the same column position (files written before components
// were supported have 目标 | StarId | 键类型 | 备注).
static bool crossIdLooksLikeComponent(const QString& text)
{
	const QString t = text.trimmed();
	if (t.isEmpty())
		return true;
	if (t.size() == 1 && t.at(0).isLetter())
		return true;
	bool ok = false;
	const int n = t.toInt(&ok);
	return ok && n >= 0 && n <= 26;
}

QString CrossIdReview::starIdToString(const CrossIdReviewEntry& e) const
{
	if (!e.hasStarId)
		return QString();
	return QString::number(e.starId);
}

// "HIP 482 B" / "482 B" style: the number plus the component letter, when known.
QString CrossIdReview::starIdWithComponent(const CrossIdReviewEntry& e) const
{
	const QString id = starIdToString(e);
	if (id.isEmpty())
		return QString();
	const QString letter = (e.keyType == QLatin1String("HIP")) ? crossIdCompLetter(e.comp) : QString();
	return letter.isEmpty() ? id : (id + QLatin1Char(' ') + letter);
}

QString CrossIdReview::currentTarget() const
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return QString();
	return entries.at(currentIndex).target;
}

QString CrossIdReview::currentMapping() const
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return QString();
	return starIdWithComponent(entries.at(currentIndex));
}

QString CrossIdReview::currentKeyType() const
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return QString();
	return entries.at(currentIndex).keyType;
}

QString CrossIdReview::currentNote() const
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return QString();
	return entries.at(currentIndex).note;
}

QString CrossIdReview::currentStarName() const
{
	const QList<StelObjectP> sel = StelApp::getInstance().getStelObjectMgr().getSelectedObject();
	if (sel.isEmpty())
		return QString();
	return sel.first()->getNameI18n();
}

bool CrossIdReview::hasUnsavedChanges() const
{
	for (const CrossIdReviewEntry& e : entries)
	{
		if (e.modified)
			return true;
	}
	return false;
}

void CrossIdReview::setHotkeysOverridden(bool enabled)
{
	if (overrideHotkeys == enabled)
		return;
	overrideHotkeys = enabled;
	updateEventFilter();
	StelApp::getInstance().getSettings()->setValue("CrossIdReview/override_hotkeys", enabled);
	setMessage(enabled ? "单键快捷键已由 Cross-ID Review 接管" : "已恢复 Stellarium 原快捷键");
}

void CrossIdReview::onDialogVisibility(bool visible)
{
	updateEventFilter();
	if (visible && dialog)
		dialog->refresh();
}

// ---------------------------------------------------------------------------
// File parsing / writing
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Mapping-file format helpers.
// The plugin accepts three on-disk shapes:
//   1. pipe-separated   `GC | StarId | type | note` (legacy, default)
//   2. tab-separated    same layout
//   3. comma-separated  CSV with a header row (`GC号,StarId,键类型,备注,...`)
// The delimiter is sniffed from the first data line; for CSV the header row is
// used to locate each column, so column order and extra columns do not matter.
// ---------------------------------------------------------------------------

static QChar crossIdDetectDelimiter(const QString& line)
{
	const int nPipe = line.count(QLatin1Char('|'));
	const int nTab = line.count(QLatin1Char('\t'));
	const int nComma = line.count(QLatin1Char(','));
	if (nPipe >= nTab && nPipe >= nComma && nPipe > 0)
		return QLatin1Char('|');
	if (nTab >= nComma && nTab > 0)
		return QLatin1Char('\t');
	if (nComma > 0)
		return QLatin1Char(',');
	return QLatin1Char('|');
}

static QStringList crossIdSplitCsv(const QString& line)
{
	QStringList out;
	QString cur;
	bool inQuotes = false;
	for (int i = 0; i < line.size(); ++i)
	{
		const QChar c = line.at(i);
		if (inQuotes)
		{
			if (c == QLatin1Char('"'))
			{
				if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"'))
				{
					cur.append(QLatin1Char('"'));
					++i;
				}
				else
					inQuotes = false;
			}
			else
				cur.append(c);
		}
		else if (c == QLatin1Char('"'))
			inQuotes = true;
		else if (c == QLatin1Char(','))
		{
			out.append(cur);
			cur.clear();
		}
		else
			cur.append(c);
	}
	out.append(cur);
	return out;
}

static QString crossIdCsvQuote(const QString& v)
{
	if (v.contains(QLatin1Char(',')) || v.contains(QLatin1Char('"')) ||
	    v.contains(QLatin1Char('\n')) || v.contains(QLatin1Char('\r')))
	{
		QString s = v;
		s.replace(QLatin1Char('"'), QLatin1String("\"\""));
		return QLatin1Char('"') + s + QLatin1Char('"');
	}
	return v;
}

// Returns true when the line is a header row; fills the column indices.
static bool crossIdParseHeader(const QStringList& f, int& hTarget, int& hId, int& hType, int& hNote, int& hComp)
{
	int id = -1, tg = -1, ty = -1, nt = -1, hc = -1;
	for (int i = 0; i < f.size(); ++i)
	{
		const QString h = f.at(i).trimmed().toLower();
		if (h.isEmpty())
			continue;
		if (h.contains(QStringLiteral("starid")) || h == QStringLiteral("主键") ||
		    h == QStringLiteral("hip/gaia") || h == QStringLiteral("gaia/hip"))
		{
			if (h.contains(QStringLiteral("前")) || h.contains(QStringLiteral("旧")) ||
			    h.contains(QStringLiteral("原")))
				continue;
			if (id < 0)
				id = i;
		}
		else if (h.contains(QStringLiteral("gc")) || h == QStringLiteral("编号") ||
		         h == QStringLiteral("目标") || h == QStringLiteral("目标编号") ||
		         h == QStringLiteral("target") || h == QStringLiteral("targetid"))
		{
			if (tg < 0)
				tg = i;
		}
		else if (h == QStringLiteral("键类型") || h == QStringLiteral("键") ||
		         h == QStringLiteral("类型") || h == QStringLiteral("type") ||
		         h == QStringLiteral("keytype"))
		{
			if (ty < 0)
				ty = i;
		}
		else if (h == QStringLiteral("备注") || h == QStringLiteral("说明") ||
		         h == QStringLiteral("note") || h == QStringLiteral("remark"))
		{
			if (nt < 0)
				nt = i;
		}
		else if (h == QStringLiteral("分量") || h == QStringLiteral("分量号") ||
		         h == QStringLiteral("component") || h == QStringLiteral("comp") ||
		         h == QStringLiteral("componentid") || h == QStringLiteral("component_id"))
		{
			if (hc < 0)
				hc = i;
		}
	}
	// Require both a StarId column and a target column, otherwise it is just data.
	if (id < 0 || tg < 0)
		return false;
	hId = id;
	hTarget = tg;
	hType = ty;
	hNote = nt;
	hComp = hc;
	return true;
}

void CrossIdReview::loadList()
{
	entries.clear();
	headerLines.clear();
	archiveLines.clear();
	pendingChanges.clear();
	archiveHeaderFound = false;
	currentIndex = -1;

	QString path = listPath;
	if (QDir::isRelativePath(path))
		path = StelFileMgr::findFile(path, StelFileMgr::Flags(StelFileMgr::File | StelFileMgr::Writable));
	if (path.isEmpty() || !QFile::exists(path))
	{
		setMessage("映射文件未找到: " + listPath);
		emit entriesChanged();
		emit currentChanged();
		return;
	}

	QFile f(path);
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
	{
		setMessage("无法打开映射文件: " + path);
		return;
	}
	QTextStream in(&f);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	in.setEncoding(QStringConverter::Utf8);
#else
	in.setCodec("UTF-8");
#endif
	bool seenData = false;
	QChar delim = QLatin1Char('|');
	bool delimFixed = false;
	int hTarget = 0, hId = -1, hType = -1, hNote = -1, hComp = -1;
	while (!in.atEnd())
	{
		QString line = in.readLine();
		if (line.startsWith(QChar(0xFEFF)))
			line.remove(0, 1);
		const QString trimmed = line.trimmed();
		if (trimmed.isEmpty() || trimmed.startsWith('#'))
		{
			// 数据行之前的注释属于文件头；数据行之后的属于末尾存档区。
			if (seenData)
			{
				// 存档区不收空行：保存时每次都会补一个空行做分隔，若把空行也算进来，
				// 反复"保存 → 重载"会让文件尾部的空行越积越多。
				if (trimmed.isEmpty())
					continue;
				archiveLines.append(line);
				if (trimmed.contains(QStringLiteral("修改存档")))
					archiveHeaderFound = true;
			}
			else
				headerLines.append(line);
			continue;
		}
		CrossIdReviewEntry e;
		if (!delimFixed)
		{
			delim = crossIdDetectDelimiter(line);
			delimFixed = true;
		}
		e.fields = (delim == QLatin1Char(',')) ? crossIdSplitCsv(line) : line.split(delim);
		if (e.fields.isEmpty())
			continue;
		// CSV header row: locate columns, keep the line as a header, do not treat as data.
		if (!seenData && hId < 0 &&
		    crossIdParseHeader(e.fields, hTarget, hId, hType, hNote, hComp))
		{
			headerLines.append(line);
			continue;
		}
		seenData = true;
		e.separator = QString(delim);
		const int tCol = (hTarget >= 0 && hTarget < e.fields.size()) ? hTarget : 0;
		e.targetRaw = e.fields.at(tCol).trimmed();
		e.target = e.targetRaw;
		bool allDigits = !e.targetRaw.isEmpty();
		for (const QChar& ch : e.targetRaw)
		{
			if (!ch.isDigit())
			{
				allDigits = false;
				break;
			}
		}
		if (allDigits && !targetPrefix.isEmpty())
			e.target = targetPrefix + QLatin1String(" ") + e.targetRaw;

		// Determine the column layout:
		//   4+ header-less columns: 目标 | StarId | 键类型 | [分量] | 备注
		//   3 columns:              目标 | HIP n / Gaia n | 备注
		//   2 columns:              目标 | StarId
		int idCol = hId;
		int typeCol = hType;
		int noteCol = hNote;
		int compCol = hComp;
		if (hId < 0)
		{
			if (e.fields.size() >= 5 && crossIdLooksLikeComponent(e.fields.at(3)))
			{
				idCol = 1;
				typeCol = 2;
				compCol = 3;
				noteCol = 4;
			}
			else if (e.fields.size() >= 4)
			{
				idCol = 1;
				typeCol = 2;
				noteCol = 3;
			}
			else if (e.fields.size() == 3)
			{
				idCol = 1;
				noteCol = 2;
			}
			else if (e.fields.size() == 2)
			{
				idCol = 1;
			}
		}
		if (idCol >= e.fields.size())
			idCol = -1;
		if (typeCol >= e.fields.size())
			typeCol = -1;
		if (noteCol >= e.fields.size())
			noteCol = -1;
		if (compCol >= e.fields.size())
			compCol = -1;
		e.compCol = compCol;
		if (compCol >= 0)
			e.comp = crossIdCompFromText(e.fields.at(compCol));

		if (idCol >= 0)
		{
			QString idText = e.fields.at(idCol).trimmed();
			QString embeddedType;
			if (idText.startsWith(QLatin1String("HIP "), Qt::CaseInsensitive))
			{
				embeddedType = "HIP";
				idText = idText.mid(4).trimmed();
			}
			else if (idText.startsWith(QLatin1String("Gaia DR3 "), Qt::CaseInsensitive))
			{
				embeddedType = "Gaia";
				idText = idText.mid(9).trimmed();
			}
			else if (idText.startsWith(QLatin1String("Gaia "), Qt::CaseInsensitive))
			{
				embeddedType = "Gaia";
				idText = idText.mid(5).trimmed();
			}
			// "482 B" / "482B": component letter carried by the id cell itself,
			// used when the file has no dedicated component column.
			static const QRegularExpression idCompRx(QStringLiteral("^(\\d+)\\s*([A-Za-z])?$"));
			const QRegularExpressionMatch idCompMatch = idCompRx.match(idText);
			if (idCompMatch.hasMatch())
			{
				idText = idCompMatch.captured(1);
				if (e.comp == 0 && idCompMatch.capturedLength(2) > 0)
					e.comp = crossIdCompFromText(idCompMatch.captured(2));
			}
			bool ok = false;
			const qlonglong id = idText.toLongLong(&ok);
			if (ok && id > 0)
			{
				e.starId = id;
				e.hasStarId = true;
				e.keyType = embeddedType;
				if (e.keyType.isEmpty() && typeCol >= 0)
					e.keyType = e.fields.at(typeCol).trimmed();
				if (e.keyType.isEmpty())
					e.keyType = (id <= 120416) ? QString("HIP") : QString("Gaia");
				// Gaia source_ids are unique by themselves: a component letter there
				// is just noise left over from a HIP-keyed row.
				if (e.keyType != QLatin1String("HIP"))
					e.comp = 0;
			}
		}
		if (noteCol >= 0)
			e.note = e.fields.at(noteCol).trimmed();

		entries.append(e);
	}
	f.close();

	currentIndex = entries.isEmpty() ? -1 : 0;
	qInfo() << "[CrossIdReview] loaded" << entries.size() << "entries from" << path;
	emit entriesChanged();
	emit currentChanged();
}

void CrossIdReview::reloadFile()
{
	if (hasUnsavedChanges() &&
	    QMessageBox::question(nullptr, "Cross-ID Review", "当前有未保存的修改，重新载入会丢弃它们。继续？",
	                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
		return;
	loadList();
	if (!entries.isEmpty())
		applyCurrent(false);
	setMessage(QString("已重新载入 %1 条映射").arg(entries.size()));
}

void CrossIdReview::importFile(const QString& path)
{
	if (path.isEmpty() || !QFile::exists(path))
		return;
	if (hasUnsavedChanges() &&
	    QMessageBox::question(nullptr, "Cross-ID Review", "当前有未保存的修改，导入新文件会丢弃它们。继续？",
	                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
		return;

	listPath = path;
	StelApp::getInstance().getSettings()->setValue("CrossIdReview/list_path", listPath);
	loadList();
	if (!entries.isEmpty())
		applyCurrent(true);
	setMessage(QString("已导入 %1 条映射: %2").arg(entries.size()).arg(path));
}

void CrossIdReview::setWriteComponent(bool enabled)
{
	if (writeComponent == enabled)
		return;
	writeComponent = enabled;
	StelApp::getInstance().getSettings()->setValue("CrossIdReview/write_component", enabled);
	setMessage(enabled
		? QStringLiteral("写入模式：带分量（如 HIP 482 B，只显示在该分量上）")
		: QStringLiteral("写入模式：不带分量（只写 HIP 号，整颗恒星的每个分量都显示）"));
	emit currentChanged();
}

void CrossIdReview::toggleWriteComponent()
{
	setWriteComponent(!writeComponent);
}

void CrossIdReview::saveFile()
{
	if (entries.isEmpty())
	{
		setMessage("没有可保存的映射");
		return;
	}
	QString path = listPath;
	if (QDir::isRelativePath(path))
		path = StelFileMgr::findFile(path, StelFileMgr::Flags(StelFileMgr::File | StelFileMgr::Writable));
	if (path.isEmpty())
	{
		setMessage("找不到可写的映射文件: " + listPath);
		return;
	}

	const QString backup = path + QLatin1String(".bak_") +
	                       QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss");
	if (!QFile::copy(path, backup))
		qWarning() << "[CrossIdReview] backup failed:" << backup;

	QFile out(path);
	if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
	{
		setMessage("保存失败: " + path);
		return;
	}
	QTextStream os(&out);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	os.setEncoding(QStringConverter::Utf8);
#else
	os.setCodec("UTF-8");
#endif
	// CSV files need a UTF-8 BOM so Excel/WPS shows Chinese correctly.
	if (!entries.isEmpty() && entries.first().separator == QLatin1String(","))
		os << QChar(0xFEFF);
	for (const QString& header : headerLines)
		os << header << "\n";
	for (CrossIdReviewEntry& e : entries)
	{
		QStringList fields = e.fields;
		const QString id = starIdToString(e);
		// The component letter lives in its own column when the file has one;
		// otherwise it rides along with the number ("482 B") and is split again on load.
		const QString idCell = starIdWithComponent(e);
		if (e.compCol >= 0)
		{
			while (fields.size() <= e.compCol)
				fields.append(QString());
			fields[e.compCol] = crossIdCompLetter(e.comp);
		}
		if (fields.size() >= 4)
		{
			while (fields.size() < 4)
				fields.append(QString());
			fields[1] = (e.compCol >= 0) ? id : idCell;
			fields[2] = e.keyType;
		}
		else if (fields.size() == 3)
		{
			fields[1] = idCell.isEmpty() ? QString() : (e.keyType + QLatin1String(" ") + idCell);
		}
		else if (fields.size() == 2)
		{
			fields[1] = idCell;
		}
		QString outLine;
		if (e.separator == QLatin1String(","))
		{
			QStringList quoted;
			for (const QString& v : fields)
				quoted.append(crossIdCsvQuote(v));
			outLine = quoted.join(e.separator);
		}
		else
			outLine = fields.join(e.separator);
		os << outLine << "\n";
		e.modified = false;
	}

	// 末尾存档：本次会话的改动追加在文件结尾，全部以 '#' 开头，
	// 读取时会被当作注释忽略，不影响正常解析。
	if (!archiveLines.isEmpty() || !pendingChanges.isEmpty())
	{
		os << "\n";
		if (!archiveHeaderFound)
		{
			// 分隔标题也要并入 archiveLines 并只由下面的循环统一写出：
			// 既不能单独写一遍（会与数组里的重复），也不能只写不存（下次保存就丢标题）。
			archiveLines.prepend(
				QStringLiteral("# ===== 修改存档（以下为人工修改记录，读取时忽略）====="));
			archiveHeaderFound = true;
		}
		for (const QString& line : archiveLines)
			os << line << "\n";
		// 本次改动写盘后必须并回 archiveLines。否则同一会话里再存一次时，
		// archiveLines 还停留在导入时的旧内容，刚写下的日志会被整段覆盖，
		// 表现为文件末尾永远只有一行、且不断被最新一条改写。
		for (const QString& line : pendingChanges)
		{
			os << line << "\n";
			archiveLines.append(line);
		}
	}
	pendingChanges.clear();
	archiveHeaderFound = true;
	out.close();
	setMessage("已保存 " + QString::number(entries.size()) + " 条映射，备份: " + QFileInfo(backup).fileName());
	emit entriesChanged();
}

// ---------------------------------------------------------------------------
// Navigation / editing
// ---------------------------------------------------------------------------

void CrossIdReview::applyCurrent(bool recenter)
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return;
	const CrossIdReviewEntry& e = entries.at(currentIndex);
	if (!e.hasStarId)
	{
		// Third category: keep the current view and selection untouched so the
		// user can locate the star manually and press M to fill the id.
		setMessage(QString("%1 无映射：请手动选中恒星后按 R 填入").arg(e.target));
		emit currentChanged();
		return;
	}

	StelObjectMgr& objMgr = StelApp::getInstance().getStelObjectMgr();
	const QString letter = (e.keyType == QLatin1String("HIP")) ? crossIdCompLetter(e.comp) : QString();
	const QString query = (e.keyType == "Gaia")
		? QString("Gaia DR3 %1").arg(e.starId)
		: (letter.isEmpty() ? QString("HIP %1").arg(e.starId)
		                    : QString("HIP %1 %2").arg(e.starId).arg(letter));
	bool found = objMgr.findAndSelect(query);
	if (!found && !letter.isEmpty())
	{
		// The catalogue may list that system as a single blended record; fall back
		// to the primary member so the view still lands on the right star.
		found = objMgr.findAndSelect(QString("HIP %1").arg(e.starId));
	}
	if (!found)
	{
		const QString alt = (e.keyType == "Gaia")
			? QString("HIP %1").arg(e.starId)
			: QString("Gaia DR3 %1").arg(e.starId);
		found = objMgr.findAndSelect(alt);
	}
	if (found && recenter)
	{
		const QList<StelObjectP> sel = objMgr.getSelectedObject();
		if (!sel.isEmpty())
		{
			// A tiny duration makes moveToObject land in a single frame: the view
			// jumps straight to the star with no visible pan animation.
			StelApp::getInstance().getCore()->getMovementMgr()->moveToObject(sel.first(), 0.001f);
		}
	}
	const QString mapping = e.keyType + QLatin1Char(' ') + starIdWithComponent(e);
	// searchHPComponent() falls back to the primary member when the catalogue has no
	// separate record for that component, so say so instead of pretending success.
	QString warning;
	if (found && !letter.isEmpty())
	{
		const QList<StelObjectP> sel = objMgr.getSelectedObject();
		const QString expected = QString("HIP %1 %2").arg(e.starId).arg(letter);
		if (!sel.isEmpty() && sel.first()->getID() != expected)
			warning = QStringLiteral("（该分量不在星表，已落到主星）");
	}
	if (found)
		setMessage(QString("%1 -> %2%3").arg(e.target).arg(mapping).arg(warning));
	else
		setMessage(QString("%1 -> %2 未找到").arg(e.target, mapping));
	emit currentChanged();
}

void CrossIdReview::gotoCurrent()
{
	applyCurrent(true);
}

void CrossIdReview::nextEntry()
{
	if (entries.isEmpty())
		return;
	currentIndex = (currentIndex + 1) % entries.size();
	applyCurrent(true);
}

void CrossIdReview::prevEntry()
{
	if (entries.isEmpty())
		return;
	currentIndex = (currentIndex - 1 + entries.size()) % entries.size();
	applyCurrent(true);
}

void CrossIdReview::copyCurrentStarId()
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return;
	const QString id = starIdWithComponent(entries.at(currentIndex));
	if (id.isEmpty())
	{
		setMessage("当前条目没有 StarId 可复制");
		return;
	}
	QGuiApplication::clipboard()->setText(id);
	setMessage("已复制 StarId " + id);
}

bool CrossIdReview::selectedStarKey(qlonglong& id, QString& type, int& comp) const
{
	comp = 0;
	const QList<StelObjectP> sel = StelApp::getInstance().getStelObjectMgr().getSelectedObject();
	if (sel.isEmpty() || sel.first()->getType() != "Star")
		return false;
	const QString objId = sel.first()->getID();
	QString num;
	if (objId.startsWith(QLatin1String("HIP ")))
	{
		type = "HIP";
		// "HIP 482 B" -> number "482", component 2
		const QStringList parts = objId.mid(4).trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
		num = parts.value(0);
		if (parts.size() > 1)
			comp = crossIdCompFromText(parts.at(1));
	}
	else if (objId.startsWith(QLatin1String("Gaia DR3 ")))
	{
		type = "Gaia";
		num = objId.mid(9).trimmed().section(QLatin1Char(' '), 0, 0);
	}
	else
	{
		return false;
	}
	bool ok = false;
	id = num.toLongLong(&ok);
	return ok && id > 0;
}

void CrossIdReview::assignSelectedStar()
{
	assignSelectedStarImpl(writeComponent);
}

//! Same as assignSelectedStar(), but never writes a component (R with the switch off).
void CrossIdReview::assignSelectedStarPlain()
{
	assignSelectedStarImpl(false);
}

//! Shared body. @p withComponent false writes a bare HIP number (comp = 0), which
//! makes the designation show up on every component of the system.
void CrossIdReview::assignSelectedStarImpl(bool withComponent)
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return;
	qlonglong id = 0;
	QString type;
	int comp = 0;
	if (!selectedStarKey(id, type, comp))
	{
		setMessage("请先点击选中一颗恒星，再按 R 填入/覆盖");
		return;
	}

	CrossIdReviewEntry& e = entries[currentIndex];
	const QString old = e.hasStarId
		? (e.keyType + QLatin1Char(' ') + starIdWithComponent(e))
		: QString();
	e.starId = id;
	e.keyType = type;
	e.hasStarId = true;
	// Only a Hipparcos number needs the component: a Gaia source_id is unique.
	// withComponent == false keeps comp = 0 on purpose, so the designation is shown
	// on every component instead of being pinned to one.
	e.comp = (withComponent && type == QLatin1String("HIP")) ? comp : 0;
	e.modified = true;

	const QString idText = QString::number(id);
	const QString compText = crossIdCompLetter(e.comp);
	QStringList fields = e.fields;
	if (e.compCol >= 0)
	{
		while (fields.size() <= e.compCol)
			fields.append(QString());
		fields[e.compCol] = compText;
	}
	// Without a component column the letter rides along in the id cell ("482 B"),
	// which loadList() splits again.
	const QString idCell = compText.isEmpty() ? idText : (idText + QLatin1Char(' ') + compText);
	if (fields.size() >= 4)
	{
		while (fields.size() < 4)
			fields.append(QString());
		fields[1] = (e.compCol >= 0) ? idText : idCell;
		fields[2] = type;
	}
	else if (fields.size() == 3)
	{
		fields[1] = type + QLatin1Char(' ') + idCell;
	}
	else if (fields.size() == 2)
	{
		fields[1] = idCell;
	}
	e.fields = fields;

	// 记入存档（保存时写到文件末尾，'#' 开头，读取时忽略）
	const QString newStr = e.keyType + QLatin1Char(' ') + starIdWithComponent(e);
	if (old != newStr)
	{
		const QString rec = QString("# [%1] %2: %3 -> %4")
			.arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"),
			     e.target,
			     old.isEmpty() ? QStringLiteral("(空)") : old,
			     newStr);
		if (pendingChanges.isEmpty() || pendingChanges.last() != rec)
			pendingChanges.append(rec);
	}

	QString where = QString();
	if (type == QLatin1String("HIP") && !withComponent)
		where = QStringLiteral("不带分量；");
	else if (type == QLatin1String("HIP") && comp == 0)
		where = QStringLiteral("星表无该 HIP 的分量信息；");
	setMessage(QString("%1: %2 -> %3（%4未保存，Ctrl+S 保存）")
	           .arg(e.target, old.isEmpty() ? QString("(空)") : old, newStr, where));
	emit entriesChanged();
	emit currentChanged();
}

// ---------------------------------------------------------------------------
// Hotkeys: intercept single keys while the plugin is active.
// Stellarium owns C/R/O/W/S/A/D, so an event filter is used to override them
// before the QAction shortcuts are resolved. No screen overlay is drawn.
// ---------------------------------------------------------------------------

bool CrossIdReview::eventFilter(QObject* obj, QEvent* ev)
{
	if (!overrideHotkeys || entries.isEmpty())
		return false;
	if (ev->type() != QEvent::KeyPress && ev->type() != QEvent::ShortcutOverride)
		return false;

	QWidget* w = qobject_cast<QWidget*>(obj);
	if (w && dialog && dialog->containsWidget(w))
		return false;   // let the window's own controls work normally

	QKeyEvent* ke = static_cast<QKeyEvent*>(ev);
	const Qt::KeyboardModifiers mods = ke->modifiers();
	// 一次物理按键会进来两趟：先 ShortcutOverride（Qt 询问是否有人独占此键），
	// 再 KeyPress。两趟都要"占用"这个键，但动作只能在 KeyPress 那趟执行，
	// 否则每按一次会前进两条（表现为隔一个条目跳一个）。
	const bool isOverride = (ev->type() == QEvent::ShortcutOverride);
	bool handled = false;
	if (mods == Qt::NoModifier)
	{
		switch (ke->key())
		{
			case Qt::Key_W:
			case Qt::Key_A:
				if (!isOverride) prevEntry();
				handled = true; break;
			case Qt::Key_S:
			case Qt::Key_D:
				if (!isOverride) nextEntry();
				handled = true; break;
			case Qt::Key_F:
				if (!isOverride) gotoCurrent();
				handled = true; break;
			case Qt::Key_C:
				if (!isOverride) copyCurrentStarId();
				handled = true; break;
			case Qt::Key_R:
				if (!isOverride) assignSelectedStar();
				handled = true; break;
			case Qt::Key_G:
				// 一次性写入、不带分量：同一条目里想改成"整颗显示"时用。
				if (!isOverride) assignSelectedStarPlain();
				handled = true; break;
			case Qt::Key_T:
				if (!isOverride) toggleWriteComponent();
				handled = true; break;
			case Qt::Key_L:
				if (!isOverride) reloadFile();
				handled = true; break;
			case Qt::Key_O:
				if (!isOverride) toggleDialog();
				handled = true; break;
			default:
				break;
		}
	}
	else if (mods == Qt::ControlModifier && ke->key() == Qt::Key_S)
	{
		if (!isOverride) saveFile();
		handled = true;
	}

	if (handled)
	{
		ev->accept();
		return true;
	}
	return false;
}
