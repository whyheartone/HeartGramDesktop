#pragma once

#include "extera/extera_inline_values.h"

#include <functional>

namespace Extera::Inline {

using Callback = std::function<void(QString)>;

void Resolve(Hit hit, double usdPerStar, Callback done);

} // namespace Extera::Inline
