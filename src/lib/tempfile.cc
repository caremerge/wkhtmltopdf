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


#include "tempfile.hh"
#include <QDir>
#include <QFile>
#include <QUuid>

#ifndef Q_OS_WIN32
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#endif

#include "dllbegin.inc"
/*!
  \file tempfile.hh
  \brief Defines the TempFile class
*/


/*!
  \class TempFile
  \brief Class responsible for creating and deleting temporary files
*/
TempFile::TempFile() {
}

TempFile::~TempFile() {
	removeAll();
}

/*!
  \brief Create a new temporary file readable and writable only by the current user
  \param ext The extension of the temporary file
  \param file If not null, opened for writing on the newly created file
  \returns Path of the new temporary file, or an empty string on failure
*/
QString TempFile::create(const QString & ext, QFile * file) {
	for (int attempt = 0; attempt < 16; ++attempt) {
		QString path = QDir::tempPath()+"/wktemp-"+QUuid::createUuid().toString().mid(1,36)+ext;
#ifdef Q_OS_WIN32
		QFile f(path);
#if QT_VERSION >= 0x050B00
		if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
			if (f.exists()) continue;
			return QString();
		}
#else
		if (f.exists()) continue;
		if (!f.open(QIODevice::WriteOnly)) return QString();
#endif
		f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
		f.close();
		paths.append(path);
		if (file) {
			file->setFileName(path);
			if (!file->open(QIODevice::WriteOnly)) return QString();
		}
		return path;
#else
		int fd = ::open(QFile::encodeName(path).constData(),
						O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
						S_IRUSR | S_IWUSR);
		if (fd < 0) {
			if (errno == EEXIST) continue;
			return QString();
		}
		paths.append(path);
		if (!file) {
			::close(fd);
			return path;
		}
		if (!file->open(fd, QIODevice::WriteOnly, QFile::AutoCloseHandle)) {
			::close(fd);
			return QString();
		}
		return path;
#endif
	}
	return QString();
}

/*!
  \brief Remove all the temporary files held by this object
*/
void TempFile::removeAll() {
	foreach (const QString &path, paths)
		QFile::remove(path);
	paths.clear();
}
