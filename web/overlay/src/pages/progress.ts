// SPDX-License-Identifier: GPL-3.0-or-later
// /overlay/progress: the milestone progress bar between the previous completed milestone
// and the next (spec l.273), its percentage, and the points still needed.
import { PROGRESS_READ_PATH } from '../constants';
import { runPage, setText } from '../page';
import { progressView, type ProgressView } from '../progress-view';
import { parseProgress, type ProgressState } from '../wire';

runPage<ProgressState, ProgressView>({
  path: PROGRESS_READ_PATH,
  parse: parseProgress,
  anchorKey: () => null,
  view: (state) => progressView(state),
  render(root, shown) {
    const view = shown.kind === 'shown' ? shown.view : null;
    const layout = view?.layout ?? '';
    if (root.dataset['layout'] !== layout) root.dataset['layout'] = layout;
    const fill = root.querySelector<HTMLElement>('#fill');
    const width = `${view?.fillPercent ?? '0'}%`;
    if (fill !== null && fill.style.width !== width) fill.style.width = width;
    const unavailable = shown.kind === 'unavailable' ? 'Unavailable' : '';
    setText(root, '#percent', view === null ? unavailable : (view.percentText ?? ''));
    const remaining = view?.remainingText;
    setText(root, '#remaining', remaining == null ? '' : `${remaining} points to go`);
  },
});
