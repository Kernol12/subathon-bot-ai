#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds and checks the Windows ZIP of the desktop program (#2055), standard library only."""


def check_folder(folder, listed):
    """The files of the unpacked program equal the list."""


def check_zip(archive, listed):
    """The members of the ZIP equal the list under one root."""


def write_zip(folder, listed, commit, output):
    """Pack the listed files into the ZIP named after the commit."""


def check_header(program):
    """The program opens no console window."""


def check_modules(modules, folder, windows, listed):
    """Every loaded library comes from the program folder or from Windows."""
