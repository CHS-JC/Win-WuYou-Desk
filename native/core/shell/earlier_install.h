// WuYou was named Atrium until version 3.3: its program, its data folder and what it had written for the user's
// account were called so. The first start under the new name takes all of that over and leaves nothing of it behind.
#pragma once

#include <filesystem>

namespace wuyou {

// Quits a WuYou still running under its old name, moves its settings into today's data folder and removes its entries
// from Windows (Installed apps, start with Windows, Start menu). Only an install that called itself WuYou is touched,
// never one of the Atrium Desktop project. False: it runs and did not quit, so this one must not start beside it.
bool TakeOverEarlierInstall();

// Moves what is in `from` and not yet in `to`, folders merged; a folder left empty goes. What `to` has is kept.
void MoveMissing(const std::filesystem::path& from, const std::filesystem::path& to);

} // namespace wuyou
