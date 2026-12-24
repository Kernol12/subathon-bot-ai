// SPDX-License-Identifier: GPL-3.0-or-later
// /overlay/progress: the milestone progress bar between the previous completed milestone
// and the next (spec l.273), its percentage, and the points still needed.
import { PROGRESS_READ_PATH } from '../constants';
import { runPage, setText } from '../page';
import { progressView, type ProgressView } from '../progress-view';
import { parseProgress, type ProgressState } from '../wire';

const words: Record<ProgressView['layout'], string> = {
  interval: 'Next milestone',
  'no-origin': 'Next milestone',
  final: 'All milestones reached',
  empty: 'No milestones',
};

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
    const percent = view?.layout === 'final' ? '100' : (view?.fillPercent ?? '0');
    if (fill !== null) {
      // At 0 the bright edge alone would still look like a little progress.
      fill.toggleAttribute('hidden', percent === '0');
      if (fill.style.width !== `${percent}%`) fill.style.width = `${percent}%`;
    }
    const unavailable = shown.kind === 'unavailable' ? 'Unavailable' : '';
    setText(root, '#label', view === null ? unavailable : words[view.layout]);
    setText(root, '#percent', view?.percentText ?? '');
    const remaining = view?.remainingText;
    setText(root, '#remaining', remaining == null ? '' : `${BigInt(remaining).toLocaleString('en')} points to go`);
  },
});
