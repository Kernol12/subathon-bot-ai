#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Collects and stages the exact files of the image that checks a backup offline (#1498)."""


def collect(source):
    """Copies each listed file of this builder into the new flat folder `source`."""


def stage(source, output):
    """Copies the listed files from the flat folder `source` to their places in the new `output`."""
    return ()
