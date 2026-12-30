// SPDX-License-Identifier: GPL-3.0-or-later
// #982: each page reads its own projection. Only the Bearer field carries
// the credential from the URL fragment, never the request path or query.

export const CREDENTIAL_FRAGMENT_KEY = 'credential';
export const CREDENTIAL_HEADER = 'Authorization';
export const CREDENTIAL_SCHEME = 'Bearer';
export const TIMER_READ_PATH = '/api/v1/overlay/timer';
export const PROGRESS_READ_PATH = '/api/v1/overlay/progress-label';
