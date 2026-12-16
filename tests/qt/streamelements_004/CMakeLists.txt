# SPDX-License-Identifier: GPL-3.0-or-later
# STREAMELEMENTS-004 (#374): row E32, the cut import and catch-up refusal. A QtTest suite, one
# native command, because the intake interface uses Qt types (advisor decision 374.3 S1).
subathon_add_qt_suite(server_streamelements_004_history
    NAME streamelements-004-history SOURCES history_refusal_tests.cpp
    LIBRARIES subathon_streamelements_history_refusal
    LABELS "streamelements-004;acceptance;qt;server")
