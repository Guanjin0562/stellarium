#ifndef CROSSIDREVIEWDIALOG_HPP
#define CROSSIDREVIEWDIALOG_HPP

#include "StelDialog.hpp"
#include "Dialog.hpp"
#include <QBoxLayout>
#include <QEvent>
#include <QLabel>
#include <QWidget>

class CrossIdReview;
class QCheckBox;
class QLineEdit;
class QPushButton;
class QSpinBox;

//! Dedicated title bar for the review window (larger, colour-coded).
class CrossIdReviewTitleBar : public TitleBar
{
public:
	explicit CrossIdReviewTitleBar(QWidget* parent = nullptr) : TitleBar(parent)
	{
		setFixedHeight(48);
		setObjectName(QStringLiteral("crossIdReviewTitleBar"));
		setStyleSheet(QStringLiteral(
			"#crossIdReviewTitleBar { background: qlineargradient(spread:pad, x1:0, y1:0, x2:1, y2:0,"
			" stop:0 #16243d, stop:1 #35507d); border-bottom: 2px solid #ffcc33; }"
			"#crossIdReviewTitleBar QLabel#stelWindowTitle { color: #ffe6a0; font-size: 18px; font-weight: 700; }"));
		if (auto* box = qobject_cast<QBoxLayout*>(layout()))
		{
			auto* badge = new QLabel(QStringLiteral("✦"), this);
			badge->setStyleSheet(QStringLiteral("color:#ffcc33; font-size:20px;"));
			badge->setFixedWidth(28);
			badge->setAlignment(Qt::AlignCenter);
			box->insertWidget(0, badge);
		}
	}
};

//! Configuration / review window of the CrossIdReview plugin.
class CrossIdReviewDialog : public StelDialog
{
	Q_OBJECT

public:
	explicit CrossIdReviewDialog(CrossIdReview* plugin);
	~CrossIdReviewDialog() override;

	//! True when @p w is this window or one of its children.
	bool containsWidget(QWidget* w) const;

public slots:
	void retranslate() override;
	void setVisible(bool visible) override;
	void refresh();

protected:
	void createDialogContent() override;
	bool eventFilter(QObject* obj, QEvent* ev) override;

private slots:
	void onImport();
	void onClearMapping();
	void onSave();
	void onReload();
	void onHotkeysToggled(bool enabled);
	void onComponentToggled(bool enabled);
	void onPickCatalog();
	void onClearCatalog();
	void onGotoCatalog();
	void onJumpToEntry();
	void onHelpToggled(bool checked);

private:
	CrossIdReview* plugin;
	QLineEdit* fileEdit;
	QLineEdit* catalogEdit;
	QLabel* catalogInfo;
	QLabel* progressLabel;
	QSpinBox* jumpSpin;
	QLabel* targetLabel;
	QLabel* mappingLabel;
	QLabel* nameLabel;
	QLabel* noteLabel;
	QLabel* messageLabel;
	QLabel* statusLabel;
	QLabel* hintLabel;
	QPushButton* assignButton;
	QPushButton* saveButton;
	QCheckBox* hotkeysBox;
	QCheckBox* componentBox;
};

#endif /* CROSSIDREVIEWDIALOG_HPP */
