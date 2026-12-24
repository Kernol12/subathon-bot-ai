// SPDX-License-Identifier: GPL-3.0-or-later
// /overlay/timer: the state in words (Not started, Time left, Paused, Grace period,
// Finished) and the remaining time of the installation's one timer.
import { TIMER_READ_PATH } from '../constants';
import { runPage, setText } from '../page';
import { timerView, type TimerView } from '../timer-view';
import { parseTimer, type TimerState } from '../wire';

// Two labels of the view read differently on the page; all others are shown as they are.
const words: Record<string, string> = { Ready: 'Not started', Running: 'Time left' };

runPage<TimerState, TimerView>({
  path: TIMER_READ_PATH,
  parse: parseTimer,
  anchorKey: (state) => state.observedUtcMs,
  view: timerView,
  render(root, shown) {
    const view = shown.kind === 'shown' ? shown.view : null;
    const label = view?.label ?? (shown.kind === 'unavailable' ? 'Unavailable' : '');
    // The styles choose the outline and the pause sign by the view's own label.
    if (root.dataset['label'] !== label) root.dataset['label'] = label;
    setText(root, '#label', words[label] ?? label);
    setText(root, '#digits', view?.digits ?? '');
  },
});
