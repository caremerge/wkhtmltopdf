// -*- mode: c++; tab-width: 4; indent-tabs-mode: t; eval: (progn (c-set-style "stroustrup") (c-set-offset 'innamespace 0)); -*-
// vi:set ts=4 sts=4 sw=4 noet :
//
// Copyright 2010 wkhtmltopdf authors
//
// This file is part of wkhtmltopdf.
//
// wkhtmltopdf is free software: you can redistribute it and/or modify
// it under the terms of the GNU Lesser General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// wkhtmltopdf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with wkhtmltopdf.  If not, see <http://www.gnu.org/licenses/>.

#include <QtTest/QtTest>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QTemporaryDir>

#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "pdf.h"
#include "tempfile.hh"

namespace {

QMap<QString, int> observedModes;

int fileMode(const QString & path) {
	struct stat st;
	if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
		return -1;
	return st.st_mode & 07777;
}

void recordTempFiles() {
	QDir dir(QDir::tempPath());
	foreach (const QString & name, dir.entryList(QStringList() << "wktemp-*", QDir::Files | QDir::System)) {
		QString path = dir.filePath(name);
		int mode = fileMode(path);
		if (mode != -1)
			observedModes[name] = observedModes.value(name, 0) | mode;
	}
}

void onPhaseChanged(wkhtmltopdf_converter *) {
	recordTempFiles();
}

void onProgressChanged(wkhtmltopdf_converter *, const int) {
	recordTempFiles();
}

class UmaskGuard {
	mode_t saved;
public:
	explicit UmaskGuard(mode_t mask): saved(::umask(mask)) {}
	~UmaskGuard() { ::umask(saved); }
};

}

class TempFileTest : public QObject {
	Q_OBJECT
	QTemporaryDir tempRoot;
private slots:
	void initTestCase();
	void cleanup();
	void createdFileIsOwnerOnly();
	void createOpensFileForWriting();
	void createUsesUniquePaths();
	void removeAllDeletesFiles();
	void conversionTempFilesAreOwnerOnly();
};

void TempFileTest::initTestCase() {
	QVERIFY(tempRoot.isValid());
	QVERIFY(::setenv("TMPDIR", QFile::encodeName(tempRoot.path()).constData(), 1) == 0);
	QCOMPARE(QDir(QDir::tempPath()).canonicalPath(), QDir(tempRoot.path()).canonicalPath());
}

void TempFileTest::cleanup() {
	QDir dir(QDir::tempPath());
	foreach (const QString & name, dir.entryList(QStringList() << "wktemp-*", QDir::Files | QDir::System))
		dir.remove(name);
	observedModes.clear();
}

void TempFileTest::createdFileIsOwnerOnly() {
	UmaskGuard mask(0);
	TempFile temp;
	QString path = temp.create(".html");
	QVERIFY(!path.isEmpty());
	QVERIFY(QFileInfo(path).fileName().startsWith("wktemp-"));
	QCOMPARE(fileMode(path), 0600);
	QCOMPARE(QFileInfo(path).ownerId(), uint(::getuid()));
}

void TempFileTest::createOpensFileForWriting() {
	UmaskGuard mask(0);
	TempFile temp;
	QFile file;
	QString path = temp.create(".pdf", &file);
	QVERIFY(!path.isEmpty());
	QVERIFY(file.isOpen());
	QVERIFY(file.isWritable());
	QCOMPARE(file.write("document"), qint64(8));
	file.close();

	QCOMPARE(fileMode(path), 0600);
	QFile check(path);
	QVERIFY(check.open(QIODevice::ReadOnly));
	QCOMPARE(check.readAll(), QByteArray("document"));
}

void TempFileTest::createUsesUniquePaths() {
	TempFile temp;
	QString first = temp.create(".html");
	QString second = temp.create(".html");
	QVERIFY(!first.isEmpty());
	QVERIFY(!second.isEmpty());
	QVERIFY(first != second);
}

void TempFileTest::removeAllDeletesFiles() {
	TempFile temp;
	QString html = temp.create(".html");
	QString pdf = temp.create(".pdf");
	QVERIFY(QFile::exists(html));
	QVERIFY(QFile::exists(pdf));
	temp.removeAll();
	QVERIFY(!QFile::exists(html));
	QVERIFY(!QFile::exists(pdf));
}

void TempFileTest::conversionTempFilesAreOwnerOnly() {
	UmaskGuard mask(0);
	wkhtmltopdf_global_settings * gs = wkhtmltopdf_create_global_settings();
	QVERIFY(wkhtmltopdf_set_global_setting(gs, "out", ""));
	wkhtmltopdf_object_settings * os = wkhtmltopdf_create_object_settings();
	wkhtmltopdf_converter * converter = wkhtmltopdf_create_converter(gs);
	wkhtmltopdf_set_phase_changed_callback(converter, onPhaseChanged);
	wkhtmltopdf_set_progress_changed_callback(converter, onProgressChanged);
	wkhtmltopdf_add_object(converter, os, "<html><body><p>Quarterly report</p></body></html>");

	QVERIFY(wkhtmltopdf_convert(converter));
	const unsigned char * data = 0;
	long size = wkhtmltopdf_get_output(converter, &data);
	QByteArray pdf(reinterpret_cast<const char *>(data), int(size));
	wkhtmltopdf_destroy_converter(converter);
	QVERIFY(pdf.startsWith("%PDF"));

	bool sawHtml = false, sawPdf = false;
	for (QMap<QString, int>::const_iterator i = observedModes.constBegin(); i != observedModes.constEnd(); ++i) {
		sawHtml |= i.key().endsWith(".html");
		sawPdf |= i.key().endsWith(".pdf");
		QVERIFY2(i.value() == 0600, qPrintable(QString("%1 has mode %2").arg(i.key()).arg(i.value(), 0, 8)));
	}
	QVERIFY(sawHtml);
	QVERIFY(sawPdf);
	QVERIFY(QDir(QDir::tempPath()).entryList(QStringList() << "wktemp-*", QDir::Files).isEmpty());
}

int main(int argc, char ** argv) {
	::setenv("QT_QPA_PLATFORM", "offscreen", 0);
	wkhtmltopdf_init(0);
	TempFileTest test;
	int result = QTest::qExec(&test, argc, argv);
	wkhtmltopdf_deinit();
	return result;
}

#include "tempfile_test.moc"
