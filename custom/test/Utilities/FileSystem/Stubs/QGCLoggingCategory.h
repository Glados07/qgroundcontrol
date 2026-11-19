#pragma once

#include <QtCore/QLoggingCategory>

// The isolated network test does not initialize application logging settings.
#define QGC_LOGGING_CATEGORY(name, ...) Q_LOGGING_CATEGORY(name, __VA_ARGS__)
