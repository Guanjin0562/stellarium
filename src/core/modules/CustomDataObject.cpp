#include "CustomDataObject.hpp"
#include "StelPainter.hpp"

// Added by Kwantsin

CustomDataObject::CustomDataObject(const QString& codesignation, const Vec3d& coordJ2000, const bool isaMarker, bool showNames, float size, const QString& icon, const Vec3f& color)
	: CustomObject(codesignation, coordJ2000, isaMarker, icon)
	, customColor(color)
	, showName(showNames)
	, customSize(size)
{
}

void CustomDataObject::draw(StelCore* core, StelPainter* painter)
{
	CustomObject::_draw(core, painter, customColor, showName, customSize);
}

QString CustomDataObject::getNameI18n() const
{
	// 星表数据（坐标可视化）的 name 是数据本身，不是界面文案：
	// 不能送 q_() 翻译（"GC" 在 zh_CN 里是 Galactic Centre，会被译成"银心"），
	// 也不能按空格拆词（"32 Cam 1" 会丢掉末段的赫维留编号）。
	return getEnglishName();
}
