#pragma once

#include <QNetworkRequest>

// Every request the app makes starts here. Qt offers HTTP/2 to every https
// host, and before 6.12.2 its HTTP/2 code can use a reply after freeing it
// (CVE-2026-134946), so the app asks for HTTP/1.1 only. Building against Qt
// 6.12.2 or later removes the need.
inline QNetworkRequest Http1Request(const QUrl &url) {
  QNetworkRequest request(url);
  request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
  return request;
}
