import { UIAbility, AbilityConstant, Want } from '@kit.AbilityKit';
import { window } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';

export default class EntryAbility extends UIAbility {
  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    hilog.info(0x4D4755, 'MHGUProbe', 'EntryAbility onCreate');
  }
  onWindowStageCreate(windowStage: window.WindowStage): void {
    windowStage.loadContent('pages/Index', (err) => {
      if (err.code) hilog.error(0x4D4755, 'MHGUProbe', 'loadContent failed: %{public}d', err.code);
      // Immersive fullscreen: extend the game behind the system navigation bar
      // so no white strip shows at the bottom in landscape.
      try {
        const win: window.Window = windowStage.getMainWindowSync();
        win.setWindowLayoutFullScreen(true);
        win.setWindowSystemBarEnable([]);
        win.setWindowKeepScreenOn(true);
      } catch (e) { hilog.warn(0x4D4755, 'MHGUProbe', 'fullscreen setup failed: %{public}s', JSON.stringify(e)); }
    });
  }
}
