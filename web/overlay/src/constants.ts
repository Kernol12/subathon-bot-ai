// SPDX-License-Identifier: GPL-3.0-or-later
// PROVISIONAL until #982 decides gap C1 (advisor decision 451.1, Q1): how an overlay
// page presents its credential and which paths it reads. These are the only values the
// pages assume about that; #982 replaces them and updates row C02, and rows K01–K07
// (a changed fragment reloads the page, #455) if the credential leaves the fragment.
//
// - The credential comes from the page URL's fragment, `#credential=<value>` (#284 D11),
//   so it never travels in the page's path or query.
// - It is sent on every read as `Authorization: Bearer <value>`.
// - The read paths are the contracted account routes whose bodies the pages parse
//   (TimerLifecycleState, MilestoneProgress); #982 may move them under its own routes.

export const CREDENTIAL_FRAGMENT_KEY = 'credential';
export const CREDENTIAL_HEADER = 'Authorization';
export const CREDENTIAL_SCHEME = 'Bearer';
export const TIMER_READ_PATH = '/api/v1/timer';
export const PROGRESS_READ_PATH = '/api/v1/milestones/progress';
