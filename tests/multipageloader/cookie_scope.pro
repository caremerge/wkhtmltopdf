TEMPLATE = app
TARGET = tst_cookie_scope
QT += testlib webkit webkitwidgets network
CONFIG += console testcase
CONFIG -= app_bundle

INCLUDEPATH += ../../src/lib ../../src/shared

SOURCES += tst_cookie_scope.cpp \
    ../../src/lib/multipageloader.cc \
    ../../src/lib/loadsettings.cc \
    ../../src/lib/tempfile.cc \
    ../../src/shared/commonarguments.cc \
    ../../src/shared/arghandler.cc \
    ../../src/shared/commandlineparserbase.cc \
    ../../src/shared/commondocparts.cc \
    ../../src/shared/outputter.cc \
    ../../src/shared/textoutputter.cc

HEADERS += ../../src/lib/multipageloader.hh \
    ../../src/lib/multipageloader_p.hh \
    ../../src/lib/loadsettings.hh \
    ../../src/lib/tempfile.hh \
    ../../src/shared/commandlineparserbase.hh \
    ../../src/shared/outputter.hh
