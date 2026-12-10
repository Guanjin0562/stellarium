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
#include "StelUtils.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSettings>
#include <QTextStream>
#include <QValidator>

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

// ---------------------------------------------------------------------------
// 坐标星表相关的小工具
//
// 下面两个函数是 SearchDialog::stringToDouble / SearchDialog::loadEpoch 的
// 逐行复刻（那边是 StelDialog 的成员，插件拿不到）。必须保持一致，否则插件
// 算出来的位置会和「导入星表」画出来的点位对不上。
// ---------------------------------------------------------------------------

//! 目标名归一化：去空白 + 大写，让 "Boss 1153"、"boss1153"、"Boss  1153" 都能命中。
static QString crossIdNormKey(const QString& s)
{
	QString k;
	k.reserve(s.size());
	for (const QChar c : s)
	{
		if (!c.isSpace())
			k.append(c.toUpper());
	}
	return k;
}

//! 把 "00h08m05.127s" / "+14°37'39.16\"" / "14.5" 这类串转成弧度（球面 lon/lat）。
static double crossIdStringToDouble(QString input, QValidator::State* state)
{
	int sign = 1;
	if (input.startsWith("-", Qt::CaseInsensitive))
	{
		sign = -1;
		input = input.mid(1);
	}
	else if (input.startsWith("+", Qt::CaseInsensitive))
	{
		sign = 1;
		input = input.mid(1);
	}

	static const QRegularExpression dmsRx(u8"^\\s*(\\d+)\\s*[d°](\\s*(\\d+(\\.\\d*)?)\\s*[m'](\\s*(\\d+(\\.\\d*)?)\\s*[s\"]\\s*)?)?$",
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression hmsRx(u8"^\\s*(\\d+)\\s*h(\\s*(\\d+(\\.\\d*)?)\\s*[m'](\\s*(\\d+(\\.\\d*)?)\\s*[s\"]\\s*)?)?$",
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression decRx(u8"^(\\d+(\\.\\d*)?)(\\s*°\\s*)?$");
	static const QRegularExpression badRx(u8"[^hdms0-9 °'\"\\.]", QRegularExpression::CaseInsensitiveOption);

	const QRegularExpressionMatch dmsMatch = dmsRx.match(input);
	const QRegularExpressionMatch hmsMatch = hmsRx.match(input);
	const QRegularExpressionMatch decMatch = decRx.match(input);

	QValidator::State dummy;
	if (state == Q_NULLPTR)
		state = &dummy;

	if (dmsMatch.hasMatch())
	{
		const double degree = dmsMatch.captured(1).toDouble();
		const double minute = dmsMatch.captured(3).toDouble();
		const double second = dmsMatch.captured(6).toDouble();
		if (degree > 360.0 || minute > 60.0 || minute < 0.0 || second > 60.0 || second < 0.0)
		{
			*state = QValidator::Invalid;
			return 0.0;
		}
		*state = QValidator::Acceptable;
		return (sign * (degree + (minute / 60.0) + (second / 3600.0))) * M_PI / 180.0;
	}
	if (hmsMatch.hasMatch())
	{
		const double hour = hmsMatch.captured(1).toDouble();
		const double minute = hmsMatch.captured(3).toDouble();
		const double second = hmsMatch.captured(6).toDouble();
		if (hour >= 24.0 || minute > 60.0 || minute < 0.0 || second > 60.0 || second < 0.0)
		{
			*state = QValidator::Invalid;
			return 0.0;
		}
		*state = QValidator::Acceptable;
		return sign * ((360.0 * hour / 24.0) + (minute * 15 / 60.0) + (second * 15 / 3600.0)) * M_PI / 180.0;
	}
	if (decMatch.hasMatch())
	{
		const double dec = decMatch.captured(1).toDouble();
		if (dec < 0.0 || dec > 360.0)
		{
			*state = QValidator::Invalid;
			return 0.0;
		}
		*state = QValidator::Acceptable;
		return sign * (dec * M_PI / 180.0);
	}
	if (input.contains(badRx))
	{
		*state = QValidator::Invalid;
		return 0.0;
	}
	*state = QValidator::Intermediate;
	return 0.0;
}

//! "J1900.0" / "B1950.0" / "JD2415020.3135" / 纯数字（当 JD）-> 儒略日。
static double crossIdEpochToJD(const QString& epoch)
{
	bool ok = false;
	double res = StelUtils::J2000;
	if (epoch.startsWith("JD", Qt::CaseInsensitive))
	{
		res = epoch.mid(2).toDouble(&ok);
	}
	else if (epoch.startsWith("B", Qt::CaseInsensitive))
	{
		const double y = epoch.mid(1).toDouble(&ok);
		if (ok)
			res = StelUtils::getJDFromBesselianEpoch(y);
	}
	else if (epoch.startsWith("J", Qt::CaseInsensitive))
	{
		const double y = epoch.mid(1).toDouble(&ok);
		if (ok)
			res = StelUtils::getJDFromJulianEpoch(y);
	}
	else if (!epoch.isEmpty())
	{
		res = epoch.toDouble(&ok);
	}
	return res;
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
	// 坐标星表：只记路径，真正索引推迟到第一次需要时（init 阶段 core 可能还没热好）
	fallbackPath = settings->value("CrossIdReview/fallback_catalog", "").toString();

	// 绑定到 bool 属性，StelAction 变成可勾选；工具栏按钮据此跟随窗口状态，
	// 而不是每次点击自行翻转（那样窗口关着图标却可能亮着）。
	addAction("actionShow_CrossIdReview", N_("Cross-ID Review"), N_("Show/hide review window"),
	          "dialogVisible", "Ctrl+Shift+K");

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

	// 启动时只把数据准备好：不 findAndSelect、不移动视角。
	// 第一次打开核查窗口时才调用 applyCurrent()，开始核查。
	loadList();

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

bool CrossIdReview::isDialogVisible() const
{
	return dialog && dialog->visible();
}

void CrossIdReview::showDialog()
{
	if (!dialog)
		return;
	const bool wasVisible = dialog->visible();
	dialog->setVisible(true);
	if (!wasVisible)
	{
		if (!reviewStarted)
		{
			reviewStarted = true;
			// 首次真正打开窗口时才选中/定位当前条目。recenter=false：
			// 只建立核查起点，视角由 F / S / D 再移动。
			applyCurrent(false);
		}
		if (toolbarButton)
			toolbarButton->setChecked(true);
	}
	dialog->refresh();
}

void CrossIdReview::setDialogVisible(bool visible)
{
	if (visible == isDialogVisible())
		return;
	if (visible)
		showDialog();
	else if (dialog)
		dialog->close();
}

void CrossIdReview::toggleDialog()
{
	setDialogVisible(!isDialogVisible());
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
	const CrossIdReviewEntry& e = entries.at(currentIndex);
	// 仅坐标星表模式：一个条目可能对应多个 HIP，全部显示，不改写星表。
	if (e.catalogEntry && !e.hipIds.isEmpty())
		return e.hipIds.join(QStringLiteral(", "));
	return starIdWithComponent(e);
}

QString CrossIdReview::catalogModeInfo() const
{
	if (!catalogOnly)
		return QString();
	int withHip = 0;
	for (const CrossIdReviewEntry& e : entries)
	{
		if (e.hasStarId)
			++withHip;
	}
	return QStringLiteral("仅坐标星表模式（只读）：共 %1 条，其中 %2 条有 HIP。")
		.arg(entries.size()).arg(withHip);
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
	// 窗口是唯一的真相来源：关闭后无论之前点过几次按钮，图标都必须灭掉。
	if (toolbarButton)
		toolbarButton->setChecked(visible);
	emit dialogVisibleChanged(visible);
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
	catalogOnly = false;
	reviewStarted = false;

	QString path = listPath;
	if (!path.isEmpty() && QDir::isRelativePath(path))
		path = StelFileMgr::findFile(path, StelFileMgr::Flags(StelFileMgr::File | StelFileMgr::Writable));
	if (path.isEmpty() || !QFile::exists(path))
	{
		// 映射文件为空 → 直接进入「仅坐标星表」模式；没有星表才报错。
		if (!fallbackPath.isEmpty())
		{
			loadCatalogEntries();
			if (catalogOnly)
				setMessage(QStringLiteral("映射文件为空：已进入仅坐标星表模式（%1 条）").arg(entries.size()));
			else
				setMessage(QStringLiteral("映射文件为空，坐标星表也没有可核查条目: %1").arg(fallbackPath));
		}
		else
		{
			setMessage(path.isEmpty() ? QStringLiteral("映射文件为空：请导入映射文件或设置坐标星表")
			                          : QStringLiteral("映射文件未找到: ") + listPath);
		}
		finishLoad();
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

	// 映射文件存在但没有任何数据行，也按「映射文件为空」处理。
	if (entries.isEmpty() && !fallbackPath.isEmpty())
	{
		loadCatalogEntries();
		if (catalogOnly)
			setMessage(QStringLiteral("映射文件无数据：已进入仅坐标星表模式（%1 条）").arg(entries.size()));
	}
	qInfo() << "[CrossIdReview] loaded" << entries.size() << "entries from" << path;
	finishLoad();
}

// ---------------------------------------------------------------------------
// 仅坐标星表模式：映射文件为空时的只读核查。
// 遍历 JSON 里所有数据表的所有条目；目标 = name + id_star（可空），
// 当前映射 = 该条目的全部 HIP；居中只取列表里的第一个 HIP。
// ---------------------------------------------------------------------------
void CrossIdReview::loadCatalogEntries()
{
	entries.clear();
	headerLines.clear();
	archiveLines.clear();
	pendingChanges.clear();
	archiveHeaderFound = false;
	currentIndex = -1;
	catalogOnly = false;

	if (fallbackPath.isEmpty())
		return;
	QFile f(fallbackPath);
	if (!f.open(QIODevice::ReadOnly))
	{
		setMessage(QStringLiteral("坐标星表打不开: %1").arg(fallbackPath));
		return;
	}
	const QByteArray raw = f.readAll();
	f.close();
	QJsonParseError err{};
	const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
	if (err.error != QJsonParseError::NoError || !doc.isArray())
	{
		setMessage(QStringLiteral("坐标星表不是合法的 JSON 数组: %1").arg(fallbackPath));
		return;
	}

	static const QRegularExpression hipRx(QStringLiteral("(\\d+)"));
	const QJsonArray tables = doc.array();
	for (const QJsonValue& tv : tables)
	{
		if (!tv.isObject())
			continue;
		const QJsonObject table = tv.toObject();
		if (!table.value(QStringLiteral("data")).isArray())
			continue;
		const QString tableId = table.value(QStringLiteral("id")).toString().trimmed();
		const QJsonArray rows = table.value(QStringLiteral("data")).toArray();
		for (const QJsonValue& rv : rows)
		{
			if (!rv.isObject())
				continue;
			const QJsonObject row = rv.toObject();
			const QString name = row.value(QStringLiteral("name")).toString().trimmed();
			if (name.isEmpty())
				continue;
			const QString idStar = row.value(QStringLiteral("id_star")).toString().trimmed();

			CrossIdReviewEntry e;
			e.catalogEntry = true;
			e.catalogTable = tableId;
			e.targetRaw = name;
			e.target = idStar.isEmpty() ? name : (name + QLatin1Char(' ') + idStar);
			e.keyType = QStringLiteral("HIP");
			e.separator = QLatin1String("|");

			// HIP 通常是数组，也可能是单个数字/字符串；全部留着显示，只用第一个居中。
			const QJsonValue hipValue = row.value(QStringLiteral("HIP"));
			auto addHip = [&e](const QString& text) {
				const QRegularExpressionMatch m = hipRx.match(text);
				if (!m.hasMatch())
					return;
				bool ok = false;
				const qlonglong id = m.captured(1).toLongLong(&ok);
				if (!ok || id <= 0)
					return;
				const QString s = QString::number(id);
				if (!e.hipIds.contains(s))
					e.hipIds.append(s);
			};
			if (hipValue.isArray())
			{
				const QJsonArray hips = hipValue.toArray();
				for (const QJsonValue& hv : hips)
				{
					if (hv.isString())
						addHip(hv.toString());
					else if (hv.isDouble())
						addHip(QString::number(hv.toDouble(), 'f', 0));
				}
			}
			else if (hipValue.isString())
				addHip(hipValue.toString());
			else if (hipValue.isDouble())
				addHip(QString::number(hipValue.toDouble(), 'f', 0));
			if (!e.hipIds.isEmpty())
			{
				e.starId = e.hipIds.first().toLongLong();
				e.hasStarId = true;
			}

			// 备注放表格来源 + 宿名/坐标，便于核对原始记录。
			QStringList noteBits;
			if (!tableId.isEmpty())
				noteBits.append(QStringLiteral("表: ") + tableId);
			const QString mansion = row.value(QStringLiteral("mansion")).toString().trimmed();
			if (!mansion.isEmpty())
				noteBits.append(QStringLiteral("宿: ") + mansion);
			const QJsonValue xv = row.value(QStringLiteral("x"));
			const QJsonValue yv = row.value(QStringLiteral("y"));
			if (!xv.isNull() && !yv.isNull())
			{
				noteBits.append(QStringLiteral("坐标: ") + xv.toVariant().toString() +
				                QLatin1String(", ") + yv.toVariant().toString());
			}
			e.note = noteBits.join(QStringLiteral("；"));
			entries.append(e);
		}
	}
	catalogOnly = !entries.isEmpty();
	qInfo() << "[CrossIdReview] catalog-only mode:" << entries.size() << "entries from" << fallbackPath;
}

void CrossIdReview::finishLoad()
{
	currentIndex = entries.isEmpty() ? -1 : restoreCurrentIndex();
	reviewStarted = false;
	emit entriesChanged();
	emit currentChanged();
}

void CrossIdReview::persistCurrentIndex()
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return;
	QSettings* settings = StelApp::getInstance().getSettings();
	settings->setValue(QStringLiteral("CrossIdReview/last_index_path"),
	                   catalogOnly ? fallbackPath : listPath);
	settings->setValue(QStringLiteral("CrossIdReview/last_index"), currentIndex);
}

int CrossIdReview::restoreCurrentIndex() const
{
	QSettings* settings = StelApp::getInstance().getSettings();
	const QString savedPath = settings->value(QStringLiteral("CrossIdReview/last_index_path")).toString();
	const QString thisPath = catalogOnly ? fallbackPath : listPath;
	if (savedPath != thisPath)
		return 0;
	int idx = settings->value(QStringLiteral("CrossIdReview/last_index"), 0).toInt();
	if (idx < 0)
		idx = 0;
	if (idx >= entries.size())
		idx = entries.size() - 1;
	return idx;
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
	setMessage(catalogOnly
		? QStringLiteral("已重新载入坐标星表 %1 条（仅坐标星表模式）").arg(entries.size())
		: QStringLiteral("已重新载入 %1 条映射").arg(entries.size()));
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

void CrossIdReview::clearMappingFile()
{
	if (hasUnsavedChanges() &&
	    QMessageBox::question(nullptr, "Cross-ID Review", "当前有未保存的修改，清除映射文件会丢弃它们。继续？",
	                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
		return;
	listPath.clear();
	StelApp::getInstance().getSettings()->setValue("CrossIdReview/list_path", QString());
	loadList();
	setMessage(catalogOnly
		? QStringLiteral("映射文件已清除：进入仅坐标星表模式（%1 条）").arg(entries.size())
		: QStringLiteral("映射文件已清除：请导入映射文件或设置坐标星表"));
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
	if (catalogOnly)
	{
		setMessage(QStringLiteral("仅坐标星表模式为只读，不会修改星表文件"));
		return;
	}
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
	persistCurrentIndex();

	// 坐标星表按需载入（只有设置了路径才会真的读文件）
	ensureFallback();

	if (!e.hasStarId)
	{
		if (catalogOnly)
		{
			setMessage(QStringLiteral("%1 没有 HIP：无法居中（仅坐标星表模式为只读）").arg(e.target));
			emit currentChanged();
			return;
		}
		// 没有主键：如果挂了坐标星表，就按目标名查坐标直接标定过去，
		// 这样也能看着星空找那颗星，而不是"视角不动"。
		Vec3d pos;
		if (currentFallbackPosition(pos))
		{
			if (recenter)
				centerOnJ2000(pos);
			setMessage(QString("%1 无映射 → 已按坐标星表定位（%2）；选中该星后按 R 填入")
			           .arg(e.target, fallbackPosText(pos)));
		}
		else
		{
			// 既没主键、坐标星表里也没有：保持原来行为，视角不动。
			setMessage(QString("%1 无映射：请手动选中恒星后按 R 填入").arg(e.target));
		}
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
	{
		setMessage(QString("%1 -> %2%3").arg(e.target).arg(mapping).arg(warning));
	}
	else
	{
		if (catalogOnly)
		{
			setMessage(QStringLiteral("%1 -> HIP %2 在本地星表中未找到")
			           .arg(e.target, starIdWithComponent(e)));
			emit currentChanged();
			return;
		}
		// 主键在本地星表里查不到（例如只有 Gaia 号的暗星没进 hip_gaia3）：
		// 退一步用坐标星表定位，至少让视角落到该编号该在的地方。
		Vec3d pos;
		if (currentFallbackPosition(pos))
		{
			if (recenter)
				centerOnJ2000(pos);
			setMessage(QString("%1 -> %2 未找到；已按坐标星表定位（%3）")
			           .arg(e.target, mapping, fallbackPosText(pos)));
		}
		else
		{
			setMessage(QString("%1 -> %2 未找到").arg(e.target, mapping));
		}
	}
	emit currentChanged();
}

// ---------------------------------------------------------------------------
// 坐标星表：给没有 HIP/Gaia 主键（或主键在本地星表里查不到）的条目标位置。
// 位置按 SearchDialog::importCoordinate 的同一套逻辑折算成 J2000 方向：
//   x/y 先按 SearchDialog::stringToDouble 解析成弧度，
//   再在「星表自带历元」下用 core->equinoxEquToJ2000() 转到 J2000。
// ---------------------------------------------------------------------------
bool CrossIdReview::setFallbackCatalog(const QString& path)
{
	fallbackPath = path;
	fallbackLoaded = false;
	fallbackValid = false;
	fallbackPos.clear();
	fallbackText.clear();
	fallbackEpoch.clear();

	StelApp::getInstance().getSettings()->setValue("CrossIdReview/fallback_catalog", path);
	if (path.isEmpty())
	{
		if (catalogOnly)
		{
			entries.clear();
			catalogOnly = false;
			currentIndex = -1;
			finishLoad();
		}
		setMessage("已清除坐标星表");
		return true;
	}
	const bool ok = ensureFallback();
	// 映射文件为空（或没有数据行）时，设置星表即切换到仅坐标星表核查。
	if (listPath.isEmpty() || catalogOnly || entries.isEmpty())
	{
		loadCatalogEntries();
		finishLoad();
		if (!entries.isEmpty())
			applyCurrent(true);
	}
	if (ok)
		setMessage(QString("坐标星表已载入：%1 个目标%2%3")
		           .arg(fallbackPos.size())
		           .arg(fallbackEpoch.isEmpty() ? QString() : QString("（历元 %1）").arg(fallbackEpoch))
		           .arg(catalogOnly ? QStringLiteral("；仅坐标星表模式：%1 条待核查").arg(entries.size())
		                            : QString()));
	else if (!catalogOnly || entries.isEmpty())
		setMessage("坐标星表载入失败：" + path);
	return ok || catalogOnly;
}

void CrossIdReview::clearFallbackCatalog()
{
	fallbackPath.clear();
	fallbackLoaded = false;
	fallbackValid = false;
	fallbackPos.clear();
	fallbackText.clear();
	fallbackEpoch.clear();
	StelApp::getInstance().getSettings()->setValue("CrossIdReview/fallback_catalog", QString());
	if (catalogOnly)
	{
		entries.clear();
		catalogOnly = false;
		currentIndex = -1;
		finishLoad();
		setMessage(QStringLiteral("已清除坐标星表，退出仅坐标星表模式"));
	}
}

bool CrossIdReview::ensureFallback()
{
	if (fallbackLoaded)
		return fallbackValid;
	fallbackLoaded = true;
	fallbackValid = false;
	if (fallbackPath.isEmpty())
		return false;

	QFile f(fallbackPath);
	if (!f.open(QIODevice::ReadOnly))
	{
		qWarning() << "[CrossIdReview] 打不开坐标星表:" << fallbackPath;
		return false;
	}
	const QByteArray raw = f.readAll();
	f.close();

	QJsonParseError err{};
	const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
	if (err.error != QJsonParseError::NoError || !doc.isArray())
	{
		qWarning() << "[CrossIdReview] 坐标星表不是合法的 JSON 数组:" << fallbackPath
		           << err.errorString();
		return false;
	}

	StelCore* core = StelApp::getInstance().getCore();
	const double savedJD = core->getJD();
	bool needRestore = false;

	const QJsonArray arr = doc.array();
	for (const QJsonValue& cv : arr)
	{
		if (!cv.isObject())
			continue;
		const QJsonObject co = cv.toObject();
		if (!co.value("data").isArray())
			continue;

		// 历元：与 importCoordinate 一致，只有 use_epoch 为真才认 epoch 字段
		const bool useEpoch = co.value("use_epoch").toBool(false);
		const QString epochStr = useEpoch ? co.value("epoch").toString("J2000.0") : QString();
		const double epochJD = useEpoch ? crossIdEpochToJD(epochStr) : StelUtils::J2000;

		// 坐标系：equatorialJ2000 直接当 J2000；其余按「历元当日赤道系」处理
		const QString cs = co.value("coordinate_system").toString();
		const bool alreadyJ2000 = (cs.compare("equatorialJ2000", Qt::CaseInsensitive) == 0);

		if (!alreadyJ2000)
		{
			// equinoxEquToJ2000() 用的是 core 当前 JD 对应的岁差矩阵，
			// 所以先把日期临时拨到星表历元，算完再拨回来。
			core->setJD(epochJD);
			core->update(0);
			needRestore = true;
		}

		const QJsonArray data = co.value("data").toArray();
		for (const QJsonValue& sv : data)
		{
			if (!sv.isObject())
				continue;
			const QJsonObject so = sv.toObject();
			const QString name = so.value("name").toString();
			if (name.isEmpty())
				continue;
			// 只支持字符串坐标（equatorial 系）；equatorial_cn 那种数字分度不支持
			if (!so.value("x").isString() || !so.value("y").isString())
				continue;
			const QString xs = so.value("x").toString();
			const QString ys = so.value("y").toString();
			if (xs.isEmpty() || ys.isEmpty())
				continue;

			QValidator::State st;
			const double lon = crossIdStringToDouble(xs, &st);
			if (st != QValidator::Acceptable)
				continue;
			const double lat = crossIdStringToDouble(ys, &st);
			if (st != QValidator::Acceptable)
				continue;

			Vec3d p;
			StelUtils::spheToRect(lon, lat, p);
			if (!alreadyJ2000)
				p = core->equinoxEquToJ2000(p, StelCore::RefractionOff);
			const QString key = crossIdNormKey(name);
			fallbackPos.insert(key, p);
			fallbackText.insert(key, xs + QStringLiteral("  ") + ys);
		}
		if (!fallbackEpoch.isEmpty() && !epochStr.isEmpty() && fallbackEpoch != epochStr)
			fallbackEpoch += QLatin1Char('/') + epochStr;
		else if (fallbackEpoch.isEmpty() && !epochStr.isEmpty())
			fallbackEpoch = epochStr;
	}

	if (needRestore)
	{
		core->setJD(savedJD);
		core->update(0);
	}

	fallbackValid = !fallbackPos.isEmpty();
	qInfo() << "[CrossIdReview] 坐标星表" << fallbackPath << "载入" << fallbackPos.size() << "个目标";
	return fallbackValid;
}

int CrossIdReview::fallbackCatalogCount()
{
	ensureFallback();
	return fallbackPos.size();
}

QString CrossIdReview::fallbackCatalogEpoch()
{
	ensureFallback();
	return fallbackEpoch;
}

bool CrossIdReview::currentHasFallbackPosition()
{
	ensureFallback();
	Vec3d pos;
	return currentFallbackPosition(pos);
}

bool CrossIdReview::currentFallbackPosition(Vec3d& pos) const
{
	if (currentIndex < 0 || currentIndex >= entries.size())
		return false;
	// ensureFallback() 非 const，这里直接查表；真正触发载入在 applyCurrent 之前
	const QString key = crossIdNormKey(entries.at(currentIndex).target);
	const auto it = fallbackPos.constFind(key);
	if (it == fallbackPos.constEnd())
		return false;
	pos = it.value();
	return true;
}

QString CrossIdReview::fallbackPosText(const Vec3d& pos) const
{
	// 优先用星表里的原始文本（就是书上印的那个值，方便对照）
	if (currentIndex >= 0 && currentIndex < entries.size())
	{
		const QString key = crossIdNormKey(entries.at(currentIndex).target);
		const auto it = fallbackText.constFind(key);
		if (it != fallbackText.constEnd())
			return it.value();
	}
	// 兜底：把它按书上的格式折算回赤道坐标
	double ra, dec;
	StelUtils::rectToSphe(&ra, &dec, pos);
	ra *= 12 / M_PI;
	if (ra < 0)
		ra += 24;
	while (dec > M_PI)
		dec -= 2 * M_PI;
	while (dec < -M_PI)
		dec += 2 * M_PI;
	const int h = int(ra);
	const int m = int((ra - h) * 60);
	const double s = (ra - h - m / 60.0) * 3600.0;
	const double dd = dec * 180 / M_PI;
	const int d = int(qAbs(dd));
	const int dm = int((qAbs(dd) - d) * 60);
	const double ds = (qAbs(dd) - d - dm / 60.0) * 3600.0;
	return QString("%1h%2m%3s %4%5°%6'%7\"")
		.arg(h, 2, 10, QLatin1Char('0'))
		.arg(m, 2, 10, QLatin1Char('0'))
		.arg(s, 6, 'f', 3, QLatin1Char('0'))
		.arg(dd < 0 ? QLatin1Char('-') : QLatin1Char('+'))
		.arg(d, 2, 10, QLatin1Char('0'))
		.arg(dm, 2, 10, QLatin1Char('0'))
		.arg(ds, 5, 'f', 2, QLatin1Char('0'));
}

void CrossIdReview::centerOnJ2000(const Vec3d& pos)
{
	StelMovementMgr* mvmgr = StelApp::getInstance().getCore()->getMovementMgr();
	if (!mvmgr)
		return;
	// 先取消选中，免得「当前星名」还显示上一颗星
	StelApp::getInstance().getStelObjectMgr().unSelect();
	mvmgr->setViewUpVector(Vec3d(0., 0., 1.));
	// 0.001s：一帧到位，不做可见的滑动
	mvmgr->moveToJ2000(pos, mvmgr->mountFrameToJ2000(Vec3d(0., 0., 1.)), 0.001f);
}

void CrossIdReview::gotoCatalogPosition()
{
	// 仅坐标星表模式下没有「按目标名回退到书上坐标」这一层，
	// X / 浏览按钮等同于按当前条目的第一个 HIP 重新居中。
	if (catalogOnly)
	{
		applyCurrent(true);
		return;
	}
	Vec3d pos;
	if (currentIndex < 0 || currentIndex >= entries.size())
		return;
	ensureFallback();
	if (!currentFallbackPosition(pos))
	{
		setMessage(QString("%1 不在坐标星表里").arg(entries.at(currentIndex).target));
		return;
	}
	centerOnJ2000(pos);
	setMessage(QString("%1 星表坐标 %2").arg(entries.at(currentIndex).target, fallbackPosText(pos)));
}

void CrossIdReview::gotoCurrent()
{
	applyCurrent(true);
}

void CrossIdReview::gotoEntry(int index)
{
	if (entries.isEmpty())
		return;
	if (index < 0)
		index = 0;
	if (index >= entries.size())
		index = entries.size() - 1;
	currentIndex = index;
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
	const QString id = currentMapping();
	if (id.isEmpty())
	{
		setMessage("当前条目没有 HIP/Gaia 主键可复制");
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
	if (catalogOnly)
	{
		setMessage(QStringLiteral("仅坐标星表模式为只读，不能回填选中星"));
		return;
	}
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
			case Qt::Key_X:
				// 不管有没有主键，直接跳到「坐标星表」里该编号的位置。
				if (!isOverride) gotoCatalogPosition();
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
