// SPDX-License-Identifier: GPL-3.0-or-later
// /overlay/timer: the state label (Ready, Running, Paused, Grace period, Finished) and
// the remaining time of the installation's one timer.
import { TIMER_READ_PATH } from '../constants';
import { runPage, setText } from '../page';
import { timerView, type TimerView } from '../timer-view';
import { parseTimer, type TimerState } from '../wire';

runPage<TimerState, TimerView>({
  path: TIMER_READ_PATH,
  parse: parseTimer,
  anchorKey: (state) => state.observedUtcMs,
  view: timerView,
  render(root, shown) {
    const view = shown.kind === 'shown' ? shown.view : null;
    setText(root, '#label', view?.label ?? (shown.kind === 'unavailable' ? 'Unavailable' : ''));
    setText(root, '#digits', view?.digits ?? '');
  },
});
