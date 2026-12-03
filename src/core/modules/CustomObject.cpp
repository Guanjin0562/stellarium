/*
 * Copyright (C) 2016 Alexander Wolf
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Suite 500, Boston, MA  02110-1335, USA.
 */

#include "CustomObject.hpp"
#include "Planet.hpp"
#include "StelObject.hpp"
#include "StelPainter.hpp"
#include "StelApp.hpp"
#include "StelCore.hpp"
#include "StelTextureMgr.hpp"
#include "StelFileMgr.hpp"
#include "StelTexture.hpp"
#include "StelProjector.hpp"
#include "StelUtils.hpp"

const QString CustomObject::CUSTOMOBJECT_TYPE = QStringLiteral("CustomObject");
Vec3f CustomObject::markerColor = Vec3f(0.1f,1.0f,0.1f);
float CustomObject::markerSize = 1.f;
float CustomObject::selectPriority = 0.f;

// Modified by Kwantsin
CustomObject::CustomObject(const QString& codesignation, const Vec3d& coordJ2000, const bool isaMarker, const QString& icon)
	: initialized(false)
	, XYZ(coordJ2000)
	, markerTexture(StelApp::getInstance().getTextureManager().createTexture(StelFileMgr::getInstallationDir()+"/textures/" + icon + ".png"))
	, designation(codesignation)
	, isMarker(isaMarker)
	, objectType(isaMarker ? N_("custom marker") : N_("custom object"))
{
	XYZ.normalize();
	initialized = true;
}

CustomObject::~CustomObject()
{
	markerTexture.clear();
}

float CustomObject::getSelectPriority(const StelCore* core) const
{
	Q_UNUSED(core)
	return selectPriority;
}

// 形如 "GC 25466 (6.02)"、"HIP 91262"、"Boss 4722" 的星表编号：ASCII 字母开头，
// 紧跟空格与数字。这类串必须原样显示，不能按空格切成两段（会丢掉末尾的星等），
// 也不能送 q_() 翻译——"GC" 在 zh_CN 里是 Galactic Centre 的缩写，会被译成"银心"。
static bool isCatalogDesignation(const QString& s)
{
	int i = 0;
	const int n = s.size();
	while (i < n && s.at(i).unicode() < 128 && s.at(i).isLetter())
		++i;
	if (i == 0)
		return false;
	int j = i;
	while (j < n && s.at(j) == QLatin1Char(' '))
		++j;
	return j > i && j < n && s.at(j).isDigit();
}

QString CustomObject::getNameI18n() const
{
	QString r = designation;
	if (isMarker)
	{
		if (isCatalogDesignation(designation))
			return r;

		QStringList cod = designation.split(" ");
		if (cod.count()>1)
			r = QString("%1 %2").arg(q_(cod.at(0)), cod.at(1));
		else
			r = q_(r);
	}
	return r;
}

QString CustomObject::getInfoString(const StelCore* core, const InfoStringGroup& flags) const
{
	QString str;
	QTextStream oss(&str);

	if (flags&Name)
		oss << "<h2>" << getNameI18n() << "</h2>";

	if (flags&ObjectType)
		oss << QString("%1: <b>%2</b>").arg(q_("Type"), getObjectTypeI18n()) << "<br />";

	// Ra/Dec etc.
	oss << getCommonInfoString(core, flags);
	oss << getSolarLunarInfoString(core, flags);
	postProcessInfoString(str, flags);
	return str;
}

Vec3f CustomObject::getInfoColor(void) const
{
	return Vec3f(1.f, 1.f, 1.f);
}

Vec3d CustomObject::getJ2000EquatorialPos(const StelCore* core) const
{
	if (getEnglishName()=="NCP") // regions: https://simbad.cds.unistra.fr/simbad/sim-basic?Ident=NCP&submit=SIMBAD+search
		return XYZ;

	if  (!isMarker && (core && core->getUseAberration() && core->getCurrentPlanet()))
	{
		const Vec3d vel = core->getAberrationVec(core->getJDE());
		Vec3d pos=XYZ+vel;
		pos.normalize();
		return pos;
	}
	else
		return XYZ;
}

float CustomObject::getVMagnitude(const StelCore* core) const
{
	Q_UNUSED(core)
	if (isMarker)
		return 3.f;
	else
		return 99.f;
}

void CustomObject::update(double deltaTime)
{
	labelsFader.update(static_cast<int>(deltaTime*1000));
}

// Modified by Kwantsin
void CustomObject::draw(StelCore* core, StelPainter* painter) {
	_draw(core, painter, markerColor, true, markerSize);
}

// Added by Kwantsin
void CustomObject::_draw(StelCore* core, StelPainter* painter, Vec3f customColor, bool showName, float customSize)
{
	Vec3d pos;
	// Check visibility of custom object
	if (!(painter->getProjector()->projectCheck(getJ2000EquatorialPos(core), pos)))
		return;

	painter->setBlending(true, GL_ONE, GL_ONE);
	painter->setColor(customColor, 1.f);

	if (isMarker)
	{
		markerTexture->bind();
		const float shift = customSize + 2.f;

		painter->drawSprite2dMode(static_cast<float>(pos[0]), static_cast<float>(pos[1]), customSize);

		if (showName && labelsFader.getInterstate() <= 0.f)
		{
			painter->drawText(static_cast<float>(pos[0]), static_cast<float>(pos[1]), getNameI18n(), 0, shift, shift, false);
		}
	}
}
