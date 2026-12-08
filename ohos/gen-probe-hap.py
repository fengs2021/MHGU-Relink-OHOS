#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成 MHGU OHOS M0 探针 HAP 工程（Vulkan 能力 + surface + swapchain 探测，日志可导出）。"""
import os

ROOT = os.path.dirname(os.path.abspath(__file__))
HAP = os.path.join(ROOT, "probe-hap")

FILES = {
"AppScope/app.json5": """{
  "app": {
    "bundleName": "com.mhgu.ohosprobe",
    "vendor": "MHGU Relink OHOS",
    "versionCode": 1000000,
    "versionName": "0.0.1",
    "icon": "$media:layered_image",
    "label": "$string:app_name"
  }
}
""",
"AppScope/resources/base/element/string.json": """{
  "string": [ { "name": "app_name", "value": "MHGU OHOS 探针" } ]
}
""",
"build-profile.json5": """{
  "app": {
    "products": [
      { "name": "default", "compileSdkVersion": "26.0.0", "compatibleSdkVersion": "26.0.0",
        "targetSdkVersion": "26.0.0", "runtimeOS": "OpenHarmony" }
    ],
    "buildModeSet": [ { "name": "debug" }, { "name": "release" } ]
  },
  "modules": [
    { "name": "entry", "srcPath": "./entry", "targets": [ { "name": "default", "applyToProducts": ["default"] } ] }
  ]
}
""",
"hvigorfile.ts": """import { appTasks } from '@ohos/hvigor-ohos-plugin';
export default { system: appTasks, plugins: [] };
""",
"oh-package.json5": """{
  "modelVersion": "6.0.0",
  "description": "MHGU Relink OHOS M0 Vulkan probe",
  "dependencies": {},
  "devDependencies": {}
}
""",
"hvigor/hvigor-config.json5": """{
  "modelVersion": "6.0.0",
  "dependencies": { "@ohos/hvigor-ohos-plugin": "6.26.8" }
}
""",
"local.properties": "sdk.dir=/root/ohos-hms/sdk-hms-4052b12129c566db2033\n",
"entry/build-profile.json5": """{
  "apiType": "stageMode",
  "buildOption": {
    "externalNativeOptions": {
      "path": "./src/main/cpp/CMakeLists.txt",
      "abiFilters": ["arm64-v8a"]
    }
  },
  "buildOptionSet": [
    { "name": "release", "arkOptions": { "obfuscation": { "ruleOptions": { "enable": false } } } }
  ],
  "targets": [ { "name": "default" } ]
}
""",
"entry/hvigorfile.ts": """import { hapTasks } from '@ohos/hvigor-ohos-plugin';
export default { system: hapTasks, plugins: [] };
""",
"entry/oh-package.json5": """{
  "name": "entry", "version": "1.0.0", "modelVersion": "26.0.0",
  "description": "MHGU OHOS M0 probe entry", "dependencies": {}
}
""",
"entry/src/main/module.json5": """{
  "module": {
    "name": "entry", "type": "entry",
    "description": "$string:module_desc",
    "mainElement": "EntryAbility",
    "deviceTypes": ["default", "tablet"],
    "deliveryWithInstall": true,
    "installationFree": false,
    "pages": "$profile:main_pages",
    "requestPermissions": [],
    "abilities": [
      {
        "name": "EntryAbility",
        "srcEntry": "./ets/entryability/EntryAbility.ets",
        "description": "$string:ability_desc",
        "icon": "$media:layered_image",
        "label": "$string:entry_name",
        "startWindowIcon": "$media:app_icon",
        "startWindowBackground": "$color:start_window_background",
        "exported": true,
        "skills": [ { "entities": ["entity.system.home"], "actions": ["action.system.home"] } ]
      }
    ]
  }
}
""",
"entry/src/main/ets/entryability/EntryAbility.ets": """import { UIAbility, AbilityConstant, Want } from '@kit.AbilityKit';
import { window } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';

export default class EntryAbility extends UIAbility {
  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    hilog.info(0x4D4755, 'MHGUProbe', 'EntryAbility onCreate');
  }
  onWindowStageCreate(windowStage: window.WindowStage): void {
    windowStage.loadContent('pages/Index', (err) => {
      if (err.code) hilog.error(0x4D4755, 'MHGUProbe', 'loadContent failed: %{public}d', err.code);
    });
  }
}
""",
"entry/src/main/ets/pages/Index.ets": """import probe from 'libmhguprobe.so';
import pasteboard from '@ohos.pasteboard';
import { hilog } from '@kit.PerformanceAnalysisKit';

@Entry
@Component
struct Index {
  @State log: string = '点下面两个按钮开始探测。\n结果会显示在这里，并同步写入 hilog (tag=MHGUOHOS)。\n导出：点“复制全部日志”，然后粘贴到微信/备忘录发给我。';
  @State busy: boolean = false;
  private xc: XComponentController = new XComponentController();

  private append(s: string): void {
    this.log = this.log + '\n' + s;
  }

  private runProbe(which: number): void {
    this.busy = true;
    try {
      let out: string = '';
      if (which === 1) out = probe.vulkanInfo();
      else {
        let sid: string = '';
        try { sid = this.xc.getXComponentSurfaceId(); } catch (e) { sid = ''; }
        out = 'XComponent surfaceId=' + sid + '\n' + probe.probeSurface(sid);
      }
      this.append('===== probe ' + which + ' =====\n' + out);
      hilog.info(0x4D4755, 'MHGUProbe', 'probe %{public}d done, %{public}d chars', which, out.length);
    } catch (e) {
      const msg = 'EXCEPTION: ' + JSON.stringify(e);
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
      Text('MHGU OHOS Vulkan 探针 M0').fontSize(20).fontWeight(FontWeight.Bold).margin({ top: 18, bottom: 8 })
      Text('枚举 GPU/扩展/Queue Family，验证 VK_OHOS_surface 与 swapchain').fontSize(12).fontColor('#888').margin({ bottom: 12 })

      XComponent({ id: 'mhguSurface', type: XComponentType.SURFACE, controller: this.xc })
        .width(300).height(160).backgroundColor('#101010').borderRadius(8).margin({ bottom: 14 })

      Button('1. 探测 Vulkan 能力')
        .width('90%').height(42).margin({ bottom: 8 }).enabled(!this.busy)
        .onClick(() => this.runProbe(1))

      Button('2. 探测 OHOS Surface / Swapchain')
        .width('90%').height(42).margin({ bottom: 8 }).enabled(!this.busy)
        .onClick(() => this.runProbe(2))

      Button('复制全部日志（粘贴发给我）')
        .width('90%').height(42).margin({ bottom: 14 })
        .backgroundColor('#2a6df4').fontColor('#ffffff')
        .onClick(() => this.copyLog())

      Scroll() {
        Text(this.log)
          .fontSize(11).fontFamily('monospace')
          .padding(10).width('100%').textAlign(TextAlign.Start)
          .onLongClick(() => {})
      }.width('94%').layoutWeight(1).backgroundColor('#f4f4f4').borderRadius(6)
    }
    .width('100%').height('100%').padding({ left: 12, right: 12 })
  }
}
""",
"entry/src/main/resources/base/element/string.json": """{
  "string": [
    { "name": "entry_name", "value": "MHGU 探针" },
    { "name": "module_desc", "value": "Vulkan 能力探测" },
    { "name": "ability_desc", "value": "MHGU OHOS M0 探针" }
  ]
}
""",
"entry/src/main/resources/base/element/color.json": """{
  "color": [ { "name": "start_window_background", "value": "#FFFFFFFF" } ]
}
""",
"entry/src/main/resources/base/profile/main_pages.json": """{ "src": ["pages/Index"] }
""",
"entry/src/main/cpp/CMakeLists.txt": """cmake_minimum_required(VERSION 3.5.0)
project(mhguprobe)
set(NATIVERENDER_ROOT_PATH ${CMAKE_CURRENT_SOURCE_DIR})
if(DEFINED PACKAGE_FIND_FILE)
  include(${PACKAGE_FIND_FILE})
endif()
include_directories(${NATIVERENDER_ROOT_PATH})
add_library(mhguprobe SHARED probe.cpp)
target_link_libraries(mhguprobe PUBLIC libace_napi.z.so libhilog_ndk.z.so libvulkan.so libnative_window.so)
""",
}

for rel, content in FILES.items():
    p = os.path.join(HAP, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w", encoding="utf-8") as f:
        f.write(content)
print("WROTE", len(FILES), "files ->", HAP)
