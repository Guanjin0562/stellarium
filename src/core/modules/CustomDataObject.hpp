#ifndef CUSTOMDATAOBJECT_HPP
#define CUSTOMDATAOBJECT_HPP

#include <CustomObject.hpp>

// Added by Kwantsin

class CustomDataObject : public CustomObject
{
public:
	CustomDataObject(const QString& codesignation, const Vec3d& coordJ2000, const bool isaMarker, bool showName, float size, const QString& icon = "cross", const Vec3f& color = Vec3f(0.1f, 1.0f, 0.1f));
	virtual void draw(StelCore* core, StelPainter* painter) override;

	//! 星表数据标签：name 是数据本身，必须原样显示，不做翻译、不拆分
	QString getNameI18n(void) const override;

private:
	Vec3f customColor;
	bool showName;
	float customSize;
};


#endif // CUSTOMDATAOBJECT_HPP