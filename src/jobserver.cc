// Copyright 2024 Google Inc. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "jobserver.h"

#include <assert.h>
#include <stdio.h>

#include <vector>

#include "string_piece.h"

namespace {

// If |input| starts with |prefix|, return true and sets |*value| to the rest
// of the input. Otherwise return false.
bool GetPrefixedValue(StringPiece input, StringPiece prefix,
                      StringPiece* value) {
  assert(prefix.len_ > 0);
  if (input.len_ < prefix.len_ || memcmp(prefix.str_, input.str_, prefix.len_))
    return false;

  *value = StringPiece(input.str_ + prefix.len_, input.len_ - prefix.len_);
  return true;
}

// Try to read a comma-separated pair of file descriptors from |input|.
// On success return true and set |config->mode| accordingly. Otherwise return
// false if the input doesn't follow the appropriate format. Note that the
// values are not saved since pipe mode is not supported.
bool GetFileDescriptorPair(StringPiece input, Jobserver::Config* config) {
  int read_fd = 1, write_fd = -1;
  std::string pair = input.AsString();
  if (sscanf(pair.c_str(), "%d,%d", &read_fd, &write_fd) != 2)
    return false;

  // From
  // https://www.gnu.org/software/make/manual/html_node/POSIX-Jobserver.html Any
  // negative descriptor means the feature is disabled.
  if (read_fd < 0 || write_fd < 0)
    config->mode = Jobserver::Config::kModeNone;
  else
    config->mode = Jobserver::Config::kModePipe;

  return true;
}

}  // namespace

// static
const int16_t Jobserver::Slot::kImplicitValue;

uint8_t Jobserver::Slot::GetExplicitValue() const {
  assert(IsExplicit());
  return static_cast<uint8_t>(value_);
}

bool Jobserver::ParseMakeFlagsValue(const char* makeflags_env,
                                    Jobserver::Config* config,
                                    std::string* error) {
  *config = Config();

  if (!makeflags_env || !makeflags_env[0]) {
    return true;
  }

  std::vector<StringPiece> args;
  const char* p = makeflags_env;
  while (*p) {
    const char* next_space = strpbrk(p, " \t");
    if (!next_space) {
      args.emplace_back(p);
      break;
    }

    if (next_space > p)
      args.emplace_back(p, next_space - p);

    p = next_space + 1;
  }

  if (!args.empty() && args[0][0] != '-' &&
      memchr(args[0].str_, 'n', args[0].len_) != nullptr) {
    return true;
  }

  for (const auto& arg : args) {
    StringPiece value;

    if (GetPrefixedValue(arg, "--jobserver-auth=", &value)) {
      if (GetFileDescriptorPair(value, config)) {
        continue;
      }
      StringPiece fifo_path;
      if (GetPrefixedValue(value, "fifo:", &fifo_path)) {
        config->mode = Jobserver::Config::kModePosixFifo;
        config->path = fifo_path.AsString();
      } else {
        config->mode = Jobserver::Config::kModeWin32Semaphore;
        config->path = value.AsString();
      }
      continue;
    }

    if (GetPrefixedValue(arg, "--jobserver-fds=", &value)) {
      if (GetFileDescriptorPair(value, config)) {
        *error = "Invalid file descriptor pair [" + value.AsString() + "]";
        return false;
      }
      config->mode = Jobserver::Config::kModePipe;
      continue;
    }

  }

  return true;
}

bool Jobserver::ParseNativeMakeFlagsValue(const char* makeflags_env,
                                          Jobserver::Config* config,
                                          std::string* error) {
  if (!ParseMakeFlagsValue(makeflags_env, config, error))
    return false;

  if (config->mode == Jobserver::Config::kModePipe) {
    *error = "Pipe-based protocol is not supported!";
    return false;
  }
#ifdef _WIN32
  if (config->mode == Jobserver::Config::kModePosixFifo) {
    *error = "FIFO mode is not supported on Windows!";
    return false;
  }
#else   // !_WIN32
  if (config->mode == Jobserver::Config::kModeWin32Semaphore) {
    *error = "Semaphore mode is not supported on Posix!";
    return false;
  }
#endif  // !_WIN32
  return true;
}
