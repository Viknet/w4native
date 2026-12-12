// SPDX-License-Identifier: ISC
#pragma once
// Like a release build of the hosted runtime: assertions compile away.
#define assert(x) ((void)0)
#define static_assert _Static_assert
