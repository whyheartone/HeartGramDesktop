#pragma once

#include "extera/extera_inline_values.h"

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class InputField;
} // namespace Ui

namespace Extera::Inline {

[[nodiscard]] Options Settings(Main::Session &session);
void Attach(Ui::InputField *field, Main::Session &session);

} // namespace Extera::Inline
