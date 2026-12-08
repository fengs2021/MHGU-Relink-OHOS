import probe from 'libmhguprobe.so';
import pasteboard from '@ohos.pasteboard';
import { hilog } from '@kit.PerformanceAnalysisKit';

@Entry
@Component
struct Index {
  @State log: string = 'MHGU OHOS Vulkan 探针 M0。点按钮开始探测，结果同步写入 hilog(tag=MHGUOHOS)。导出请点"复制全部日志"。';
  @State busy: boolean = false;
  private xc: XComponentController = new XComponentController();

  private append(s: string): void {
    this.log = this.log + '\n' + s;
  }

  private runProbe(which: number): void {
    this.busy = true;
    try {
      let out: string = '';
      if (which === 1) {
        out = probe.vulkanInfo();
      } else {
        let sid: string = '';
        try {
          sid = this.xc.getXComponentSurfaceId();
        } catch (e) {
          sid = '';
        }
        out = 'XComponent surfaceId=' + sid + '\n' + probe.probeSurface(sid);
      }
      this.append('===== probe ' + which.toString() + ' =====\n' + out);
      hilog.info(0x4D4755, 'MHGUProbe', 'probe done, %{public}d chars', out.length);
    } catch (e) {
      const msg: string = 'EXCEPTION: ' + JSON.stringify(e);
      this.append(msg);
      hilog.error(0x4D4755, 'MHGUProbe', '%{public}s', msg);
    }
    this.busy = false;
  }

  private copyLog(): void {
    try {
      let data = pasteboard.createData(pasteboard.MIMETYPE_TEXT_PLAIN, this.log);
      pasteboard.getSystemPasteboard().setData(data);
      this.append('[日志已复制到剪贴板]');
    } catch (e) {
      this.append('[复制失败] ' + JSON.stringify(e));
    }
  }

  build() {
    Column() {
      Text('MHGU OHOS Vulkan 探针 M0')
        .fontSize(20).fontWeight(FontWeight.Bold).margin({ top: 18, bottom: 8 })
      Text('枚举 GPU/扩展/Queue Family，验证 VK_OHOS_surface 与 swapchain')
        .fontSize(12).fontColor('#888888').margin({ bottom: 12 })

      XComponent({ id: 'mhguSurface', type: XComponentType.SURFACE, controller: this.xc })
        .width(300).height(160).backgroundColor('#101010').borderRadius(8).margin({ bottom: 14 })

      Button('1. 探测 Vulkan 能力')
        .width('90%').height(42).margin({ bottom: 8 }).enabled(!this.busy)
        .onClick(() => this.runProbe(1))

      Button('2. 探测 OHOS Surface / Swapchain')
        .width('90%').height(42).margin({ bottom: 8 }).enabled(!this.busy)
        .onClick(() => this.runProbe(2))

      Button('复制全部日志(粘贴发给我)')
        .width('90%').height(42).margin({ bottom: 14 })
        .backgroundColor('#2a6df4').fontColor('#ffffff')
        .onClick(() => this.copyLog())

      Scroll(this.scroller) {
        Text(this.log)
          .fontSize(11).fontFamily('monospace')
          .padding(10).width('100%').textAlign(TextAlign.Start)
      }
      .width('94%').layoutWeight(1).backgroundColor('#f4f4f4').borderRadius(6)
    }
    .width('100%').height('100%').padding({ left: 12, right: 12 })
  }

  private scroller: Scroller = new Scroller();
}
