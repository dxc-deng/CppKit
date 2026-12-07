#pragma once

// Umbrella header: includes the logger core, configuration helpers, and all
// built-in sinks. Modules that only emit log messages can include the lighter
// <cppkit/log/Logger.h> instead.
#include <cppkit/log/AsyncSink.h>
#include <cppkit/log/CallbackSink.h>
#include <cppkit/log/ConsoleSink.h>
#include <cppkit/log/FileSink.h>
#include <cppkit/log/Formatter.h>
#include <cppkit/log/LogConfig.h>
#include <cppkit/log/LogLevel.h>
#include <cppkit/log/LogRecord.h>
#include <cppkit/log/Logger.h>
#include <cppkit/log/RotatingFileSink.h>
#include <cppkit/log/Sink.h>
