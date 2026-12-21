/*
 * H-Tune — correção de afinação vocal
 * Copyright (C) 2026 Anderson Höfelmann
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "HTunePlugin.hpp"

START_NAMESPACE_DISTRHO

Plugin* createPlugin()
{
    return new HTunePlugin();
}

END_NAMESPACE_DISTRHO
