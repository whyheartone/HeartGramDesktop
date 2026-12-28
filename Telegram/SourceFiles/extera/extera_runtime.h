#pragma once

// A single-file portable build carries the Python runtime and the plugin
// scripts as a zip appended to the exe; they are unpacked next to it.
namespace Extera::Runtime {

// False if unpacking an embedded runtime failed. Also supports unpacked builds.
[[nodiscard]] bool Ensure();

} // namespace Extera::Runtime
