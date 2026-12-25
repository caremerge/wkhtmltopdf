# Tests for temporary files created during conversion.
# Build after the library (bin/libwkhtmltox), from this directory:
#   qmake && make && ./tempfile_test

TEMPLATE = app
TARGET = tempfile_test
CONFIG += console testcase
CONFIG -= app_bundle
QT += core testlib
QT -= gui

INCLUDEPATH += $$PWD/../src/lib
DEFINES += BUILDING_WKHTMLTOX
LIBS += -L$$PWD/../bin -lwkhtmltox
QMAKE_RPATHDIR += $$PWD/../bin

HEADERS += ../src/lib/tempfile.hh
SOURCES += tempfile_test.cc ../src/lib/tempfile.cc
