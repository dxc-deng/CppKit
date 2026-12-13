#pragma once

#include <cppkit/Error.h>
#include <cppkit/http/HttpTypes.h>
#include <cppkit/net/TcpConnection.h>

#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace cppkit::http {

// Streaming HTTP response using Transfer-Encoding: chunked. write()/finish()
// are thread-safe, so a handler may keep the shared_ptr and produce data from
// another thread. Streaming responses always close the connection after finish.
class HttpResponseStream : public std::enable_shared_from_this<HttpResponseStream> {
 public:
  using Ptr = std::shared_ptr<HttpResponseStream>;

  ~HttpResponseStream();

  void set_status(int status);
  void set_header(std::string name, std::string value);

  void start();
  void write(std::string_view chunk);
  void finish();
  void close();

  Status try_start();
  Status try_write(std::string_view chunk);
  Status try_finish();

  bool active() const;
  bool started() const;

 private:
  friend class HttpServer;

  HttpResponseStream(net::TcpConnectionPtr connection, Version version, bool head);

  Status start_locked();
  Status send_locked(std::string data);
  void detach();

  mutable std::mutex mutex_;
  net::TcpConnectionPtr connection_;
  HttpHeaders headers_;
  Version version_;
  int status_ = 200;
  bool head_ = false;
  bool started_ = false;
  bool finished_ = false;
};

}  // namespace cppkit::http
