// SPDX-License-Identifier: GPL-3.0-or-later
// /overlay/progress: the milestone progress bar between the previous completed milestone
// and the next (spec l.273), the next one's name, the percentage and the points still needed.
import { PROGRESS_READ_PATH } from '../constants';
import { runPage, setText } from '../page';
import { progressView, type ProgressView } from '../progress-view';
import { parseProgress, type ProgressState } from '../wire';

type LabelledView = ProgressView & { label: string };

// The view with its label. A next milestone without a name shows its number.
function labelledView(state: ProgressState): LabelledView {
  const view = progressView(state);
  if (view.layout === 'empty') return { ...view, label: 'No milestones' };
  if (view.layout === 'final') return { ...view, label: 'All milestones reached' };
  return { ...view, label: state.nextName ?? `Milestone ${state.completedCount + 1}` };
}

runPage<ProgressState, LabelledView>({
  path: PROGRESS_READ_PATH,
  parse: parseProgress,
  anchorKey: () => null,
  view: (state) => labelledView(state),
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
    setText(root, '#label', view === null ? unavailable : view.label);
    setText(root, '#percent', view?.percentText ?? '');
    const remaining = view?.remainingText;
    setText(root, '#remaining', remaining == null ? '' : `${BigInt(remaining).toLocaleString('en')} points to go`);
  },
});
