#include <QApplication>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QWebSettings>

#include <commandlineparserbase.hh>
#include <loadsettings.hh>
#include <multipageloader.hh>
#include <multipageloader_p.hh>

namespace {

const char kCookieName[] = "session";
const char kCookieValue[] = "placeholder-session-value";

class PageLoadParser : public CommandLineParserBase {
public:
	wkhtmltopdf::settings::LoadPage page;

	PageLoadParser() {
		mode(1);
		section("Page");
		addPageLoadArgs(page);
	}

	QString appName() const { return "wkhtmltopdf"; }
	void usage(FILE *, bool) const {}
	void manpage(FILE *) const {}
	void readme(FILE *, bool) const {}
};

class RecordingServer : public QObject {
public:
	explicit RecordingServer(QObject *parent = 0) : QObject(parent) {
		QObject::connect(&server, &QTcpServer::newConnection, this, &RecordingServer::acceptConnection);
	}

	bool listen(const QHostAddress &address) { return server.listen(address, 0); }
	quint16 port() const { return server.serverPort(); }

	void setReply(const QByteArray &type, const QByteArray &payload) {
		contentType = type;
		body = payload;
	}

	QList<QByteArray> requests;

private:
	void acceptConnection() {
		while (server.hasPendingConnections()) {
			QTcpSocket *socket = server.nextPendingConnection();
			QByteArray *buffer = new QByteArray;
			QObject::connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer]() {
				buffer->append(socket->readAll());
				if (socket->property("recorded").toBool())
					return;
				if (!buffer->contains("\r\n\r\n"))
					return;
				socket->setProperty("recorded", true);
				requests.append(*buffer);
				QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: " + contentType
					+ "\r\nContent-Length: " + QByteArray::number(body.size())
					+ "\r\nConnection: close\r\n\r\n" + body;
				socket->write(response);
				socket->disconnectFromHost();
			});
			QObject::connect(socket, &QTcpSocket::disconnected, socket, [socket, buffer]() {
				delete buffer;
				socket->deleteLater();
			});
		}
	}

	QTcpServer server;
	QByteArray contentType;
	QByteArray body;
};

bool cookieHeaderCarriesSession(const QByteArray &raw)
{
	const int end = raw.indexOf("\r\n\r\n");
	const QByteArray headers = end >= 0 ? raw.left(end) : raw;
	const QList<QByteArray> lines = headers.split('\n');
	const QByteArray needle = QByteArray(kCookieName) + "=" + kCookieValue;
	for (int i = 0; i < lines.size(); ++i) {
		const QByteArray line = lines.at(i).trimmed();
		if (line.toLower().startsWith("cookie:") && line.contains(needle))
			return true;
	}
	return false;
}

QByteArray requestPaths(const QList<QByteArray> &requests)
{
	QByteArray summary;
	for (int i = 0; i < requests.size(); ++i) {
		const int end = requests.at(i).indexOf("\r\n");
		summary += requests.at(i).left(end < 0 ? 120 : end);
		summary += " cookie=";
		summary += cookieHeaderCarriesSession(requests.at(i)) ? "yes" : "no";
		summary += "\n";
	}
	return summary;
}

} // namespace

class CookieScopeTest : public QObject {
	Q_OBJECT
private slots:
	void sessionCookieIsNotSentToAnotherHost();
	void extraCookieMatchesOnlyPageHost_data();
	void extraCookieMatchesOnlyPageHost();
};

void CookieScopeTest::extraCookieMatchesOnlyPageHost_data()
{
	QTest::addColumn<QString>("pageUrl");
	QTest::addColumn<QString>("requestUrl");
	QTest::addColumn<bool>("sent");

	QTest::newRow("same page") << "http://example.com/app/page" << "http://example.com/app/page" << true;
	QTest::newRow("other path on host") << "http://example.com/app/page" << "http://example.com/static/a.css" << true;
	QTest::newRow("other port on host") << "http://example.com/" << "http://example.com:8080/a.png" << true;
	QTest::newRow("host case") << "http://EXAMPLE.com/" << "http://example.com/a.png" << true;
	QTest::newRow("https page") << "https://example.com/" << "https://example.com/a.js" << true;
	QTest::newRow("other host") << "http://example.com/" << "http://example.org/a.png" << false;
	QTest::newRow("subdomain") << "http://example.com/" << "http://cdn.example.com/a.png" << false;
	QTest::newRow("parent domain") << "http://www.example.com/" << "http://example.com/a.png" << false;
	QTest::newRow("suffix lookalike") << "http://example.com/" << "http://badexample.com/a.png" << false;
	QTest::newRow("prefix lookalike") << "http://example.com/" << "http://example.com.example.org/a.png" << false;
	QTest::newRow("userinfo lookalike") << "http://example.com/" << "http://example.com@example.org/a.png" << false;
	QTest::newRow("https page to http") << "https://example.com/" << "http://example.com/a.png" << false;
	QTest::newRow("other address") << "http://127.0.0.1/" << "http://127.0.0.2/a.png" << false;
	QTest::newRow("localhost to address") << "http://localhost/" << "http://127.0.0.1/a.png" << false;
	QTest::newRow("local file") << "file:///tmp/page.html" << "http://example.org/a.png" << false;
}

void CookieScopeTest::extraCookieMatchesOnlyPageHost()
{
	QFETCH(QString, pageUrl);
	QFETCH(QString, requestUrl);
	QFETCH(bool, sent);

	wkhtmltopdf::MyCookieJar jar;
	jar.useCookie(QUrl(pageUrl), kCookieName, kCookieValue);
	const QList<QNetworkCookie> cookies = jar.cookiesForUrl(QUrl(requestUrl));
	QCOMPARE(cookies.size(), sent ? 1 : 0);
	if (sent) {
		QCOMPARE(cookies.first().name(), QByteArray(kCookieName));
		QCOMPARE(cookies.first().value(), QByteArray(kCookieValue));
	}

	jar.clearExtraCookies();
	QVERIFY(jar.cookiesForUrl(QUrl(pageUrl)).isEmpty());
}

void CookieScopeTest::sessionCookieIsNotSentToAnotherHost()
{
	RecordingServer pageHost;
	RecordingServer otherHost;
	QVERIFY2(pageHost.listen(QHostAddress("127.0.0.1")), "page host failed to listen");
	QVERIFY2(otherHost.listen(QHostAddress("127.0.0.2")), "other host failed to listen");

	const QString otherOrigin = QString("http://127.0.0.2:%1").arg(otherHost.port());
	const QByteArray html =
		"<!DOCTYPE html><html><head>"
		"<link rel=\"stylesheet\" href=\"" + otherOrigin.toUtf8() + "/style.css\">"
		"</head><body>"
		"<img src=\"" + otherOrigin.toUtf8() + "/pixel.gif\" alt=\"\">"
		"<script src=\"" + otherOrigin.toUtf8() + "/app.js\"></script>"
		"</body></html>";
	pageHost.setReply("text/html; charset=utf-8", html);
	otherHost.setReply("text/plain", QByteArray("ok"));

	PageLoadParser parser;
	ArgHandler *cookie = parser.longToHandler.value(QString::fromLatin1("cookie"));
	QVERIFY2(cookie, "--cookie was not registered");
	const char *cookieArgs[] = {kCookieName, kCookieValue};
	QVERIFY((*cookie)(cookieArgs, parser, 0));
	QCOMPARE(parser.page.cookies.size(), 1);

	wkhtmltopdf::settings::LoadGlobal global;
	wkhtmltopdf::MultiPageLoader loader(global, 96, true);
	QObject::connect(&loader, &wkhtmltopdf::MultiPageLoader::warning, [](QString text) {
		qWarning("%s", qPrintable(text));
	});
	QObject::connect(&loader, &wkhtmltopdf::MultiPageLoader::error, [](QString text) {
		qWarning("%s", qPrintable(text));
	});

	const QUrl pageUrl(QString("http://127.0.0.1:%1/page").arg(pageHost.port()));
	wkhtmltopdf::LoaderObject *resource = loader.addResource(pageUrl, parser.page);
	QVERIFY(resource);
	resource->page.settings()->setAttribute(QWebSettings::AutoLoadImages, true);
	resource->page.settings()->setAttribute(QWebSettings::JavascriptEnabled, true);

	QEventLoop loop;
	QTimer timeout;
	timeout.setSingleShot(true);
	QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
	QObject::connect(&loader, &wkhtmltopdf::MultiPageLoader::loadFinished, &loop, &QEventLoop::quit);
	timeout.start(15000);
	loader.load();
	loop.exec();
	QTest::qWait(300);

	const QByteArray pageSummary = requestPaths(pageHost.requests);
	const QByteArray otherSummary = requestPaths(otherHost.requests);
	QVERIFY2(!pageHost.requests.isEmpty(),
		qPrintable(QString("page host received no request\nother:\n%1")
			.arg(QString::fromUtf8(otherSummary))));
	QVERIFY2(!otherHost.requests.isEmpty(),
		qPrintable(QString("other host received no subresource request, so cookie scope was not exercised\npage:\n%1")
			.arg(QString::fromUtf8(pageSummary))));

	bool pageHostGotCookie = false;
	for (int i = 0; i < pageHost.requests.size(); ++i)
		pageHostGotCookie = pageHostGotCookie || cookieHeaderCarriesSession(pageHost.requests.at(i));
	QVERIFY2(pageHostGotCookie,
		qPrintable(QString("page host did not receive the supplied session cookie\npage:\n%1")
			.arg(QString::fromUtf8(pageSummary))));

	for (int i = 0; i < otherHost.requests.size(); ++i) {
		QVERIFY2(!cookieHeaderCarriesSession(otherHost.requests.at(i)),
			qPrintable(QString("supplied session cookie was sent to a different host\npage:\n%1other:\n%2")
				.arg(QString::fromUtf8(pageSummary), QString::fromUtf8(otherSummary))));
	}
}

int main(int argc, char **argv)
{
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QApplication app(argc, argv);
	CookieScopeTest test;
	return QTest::qExec(&test, argc, argv);
}

#include "tst_cookie_scope.moc"
