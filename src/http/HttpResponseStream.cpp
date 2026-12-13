#include <cppkit/http/HttpResponseStream.h>

#include <cppkit/http/HttpSerializer.h>

#include <charconv>
#include <utility>

namespace cppkit::http {

HttpResponseStream::HttpResponseStream(net::TcpConnectionPtr connection, Version version,
                                       bool head)
    : connection_(std::move(connection)), version_(version), head_(head) {}

HttpResponseStream::~HttpResponseStream() { close(); }

void HttpResponseStream::set_status(int status) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!started_) {
    status_ = status;
  }
}

void HttpResponseStream::set_header(std::string name, std::string value) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!started_) {
    headers_.set(std::move(name), std::move(value));
  }
}

void HttpResponseStream::start() {
  std::lock_guard<std::mutex> lock(mutex_);
  start_locked();
}

void HttpResponseStream::start_locked() {
  if (started_ || !connection_) {
    return;
  }
  started_ = true;

  HttpResponse response;
  response.version = version_;
  response.status = status_;
  response.headers = headers_;
  response.headers.set("Transfer-Encoding", "chunked");
  response.headers.set("Connection", "close");
  response.keep_alive = false;
  send_locked(serialize(response));
}

void HttpResponseStream::write(std::string_view chunk) {
  if (head_) {
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (finished_ || chunk.empty()) {
    return;
  }
  start_locked();
  if (!connection_) {
    return;
  }

  char size_buffer[32] = {};
  const auto [end, error] = std::to_chars(size_buffer, size_buffer + sizeof(size_buffer),
                                          chunk.size(), 16);
  if (error != std::errc()) {
    return;
  }

  std::string frame;
  frame.reserve(static_cast<std::size_t>(end - size_buffer) + chunk.size() + 4);
  frame.append(size_buffer, end);
  frame += "\r\n";
  frame.append(chunk.data(), chunk.size());
  frame += "\r\n";
  send_locked(std::move(frame));
}

void HttpResponseStream::finish() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (finished_) {
    return;
  }
  start_locked();
  if (!head_ && connection_) {
    send_locked("0\r\n\r\n");
  }
  finished_ = true;
  net::TcpConnectionPtr connection = std::move(connection_);
  if (connection) {
    connection->shutdown();
  }
}

void HttpResponseStream::close() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (finished_) {
    return;
  }
  finished_ = true;
  net::TcpConnectionPtr connection = std::move(connection_);
  if (connection) {
    connection->force_close();
  }
}

bool HttpResponseStream::active() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return !finished_;
}

bool HttpResponseStream::started() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return started_;
}

void HttpResponseStream::send_locked(std::string data) {
  if (connection_) {
    connection_->send(data);
  }
}

void HttpResponseStream::detach() {
  std::lock_guard<std::mutex> lock(mutex_);
  finished_ = true;
  connection_.reset();
}

}  // namespace cppkit::http
