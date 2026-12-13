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

void HttpResponseStream::start() { (void)try_start(); }

Status HttpResponseStream::try_start() {
  std::lock_guard<std::mutex> lock(mutex_);
  return start_locked();
}

Status HttpResponseStream::start_locked() {
  if (started_) {
    return cppkit::ok();
  }
  if (!connection_) {
    return cppkit::fail(cppkit::errc::k_closed, "response stream is detached");
  }
  started_ = true;

  HttpResponse response;
  response.version = version_;
  response.status = status_;
  response.headers = headers_;
  response.headers.set("Transfer-Encoding", "chunked");
  response.headers.set("Connection", "close");
  response.keep_alive = false;

  auto wire = try_serialize(response);
  if (!wire) {
    finished_ = true;
    connection_->force_close();
    connection_.reset();
    return std::unexpected(wire.error());
  }
  return send_locked(std::move(*wire));
}

void HttpResponseStream::write(std::string_view chunk) { (void)try_write(chunk); }

Status HttpResponseStream::try_write(std::string_view chunk) {
  if (head_) {
    return cppkit::ok();
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (finished_) {
    return cppkit::fail(cppkit::errc::k_closed, "response stream is finished");
  }
  if (chunk.empty()) {
    return cppkit::ok();
  }

  Status status = start_locked();
  if (!status) {
    return status;
  }
  if (!connection_) {
    return cppkit::fail(cppkit::errc::k_closed, "response stream is detached");
  }

  char size_buffer[32] = {};
  const auto [end, error] = std::to_chars(size_buffer, size_buffer + sizeof(size_buffer),
                                          chunk.size(), 16);
  if (error != std::errc()) {
    return cppkit::fail(cppkit::errc::k_unknown, "chunk size formatting failed");
  }

  std::string frame;
  frame.reserve(static_cast<std::size_t>(end - size_buffer) + chunk.size() + 4);
  frame.append(size_buffer, end);
  frame += "\r\n";
  frame.append(chunk.data(), chunk.size());
  frame += "\r\n";

  status = send_locked(std::move(frame));
  if (!status) {
    finished_ = true;
    connection_.reset();
  }
  return status;
}

void HttpResponseStream::finish() { (void)try_finish(); }

Status HttpResponseStream::try_finish() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (finished_) {
    return cppkit::ok();
  }

  Status status = start_locked();
  if (!status) {
    return status;
  }
  if (!head_ && connection_) {
    status = send_locked("0\r\n\r\n");
  }
  finished_ = true;
  net::TcpConnectionPtr connection = std::move(connection_);
  if (connection) {
    connection->shutdown();
  }
  return status;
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

Status HttpResponseStream::send_locked(std::string data) {
  if (!connection_) {
    return cppkit::fail(cppkit::errc::k_closed, "response stream is detached");
  }
  return connection_->try_send(data);
}

void HttpResponseStream::detach() {
  std::lock_guard<std::mutex> lock(mutex_);
  finished_ = true;
  connection_.reset();
}

}  // namespace cppkit::http
