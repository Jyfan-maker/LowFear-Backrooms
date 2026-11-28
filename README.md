# 低恐后室（Low-Fear Backrooms）

计算机图形图像处理上机作业：第一人称视角的程序化「后室」场景，使用 **C++17 + OpenGL 3.3 Core + GLFW + GLAD + GLM**。无游戏引擎、无渲染框架、无模型/场景加载库、无外部图片/模型/贴图/音频文件。全部几何由代码生成，全部纹理在运行时由算法生成。

---

## 一、运行环境与编译

`include/` 下有 `Shader.h`、`Camera.h`。第三方库（GLFW 3.4 源码包、GLAD、GLM 0.9.8.5）因体积较大未随仓库提交，请自行下载并按下述 `tools/` 目录结构解压；窗口需要支持 OpenGL 3.3 Core 的显卡/驱动。

依赖下载地址：
- GLFW 3.4 source package：https://www.glfw.org/download.html
- GLAD（GL 3.3 / core / Generate a loader）：https://glad.dav1d.de/
- GLM 0.9.8.5：https://github.com/g-truc/glm/releases

解压后的目录结构应为：
```
tools/glfw/glfw-3.4/     # GLFW 源码根目录
tools/glad/include/      # glad/glad.h 与 KHR/khrplatform.h
tools/glad/src/glad.c
tools/glm/glm/           # glm.hpp 所在目录
```

### 方式 A：MSYS2 UCRT64 g++（本项目实测通过）

```bash
# 1) 首次使用：用 gcc 把 GLFW 编译成静态库（已生成于 tools/glfw/glfw-3.4/build/libglfw3.a）
cd tools/glfw/glfw-3.4 && mkdir -p build && cd build
for f in context.c init.c input.c monitor.c platform.c vulkan.c window.c \
         wgl_context.c win32_init.c win32_joystick.c win32_module.c \
         win32_monitor.c win32_thread.c win32_time.c win32_window.c \
         egl_context.c osmesa_context.c null_init.c null_window.c \
         null_monitor.c null_joystick.c; do
  gcc -c -O2 -D_GLFW_WIN32 -D_GLFW_WGL -DUNICODE -D_UNICODE \
      -I../src -I../include ../src/$f -o ${f%.c}.o
done
ar rcs libglfw3.a *.o

# 2) 回到项目根目录编译主程序（build 目录需上溯 4 层）
cd ../../../..
g++ -std=c++17 -O2 src/main.cpp tools/glad/src/glad.c \
  -Iinclude -Itools/glad/include -Itools/glfw/glfw-3.4/include -Itools/glm/glm \
  -Ltools/glfw/glfw-3.4/build -lglfw3 -lz \
  -lopengl32 -lgdi32 -luser32 -lkernel32 -lwinmm \
  -o Backrooms.exe
```

### 方式 B：Visual Studio 2022

新建空项目，把 `src/main.cpp`、`tools/glad/src/glad.c` 加入源文件；VC++ 目录的包含目录加入 `include/`、`tools/glad/include/`、`tools/glfw/glfw-3.4/include/`、`tools/glm/glm/`；库目录加入 `tools/glfw/glfw-3.4/build/`；链接器输入加入 `glfw3.lib;opengl32.lib;zlib.lib`。

### 运行

```bash
./Backrooms.exe             # 交互模式：WASD 移动，鼠标转向，ESC 退出，F9 手动截图
./Backrooms.exe --capture   # 自动遍历 6 个取景点并保存到 screenshots/scene_1..6.png
```

运行时工作目录需为项目根目录，因为着色器 `shaders/*.vert`、`*.frag` 在运行时从磁盘读取。

---

## 二、场景搭建说明

### 1. 几何与布局（全部由代码生成的顶点数据）

采用 15×15 的网格：先用带分支的随机游走生长出连通的走廊网络，再随机开凿若干房间并补充连接形成环路与分支；若出现多个不连通区域，自动用 L 形走廊把它们接成一个连通分量，保证**每次启动随机生成、空间连通、可走通**。格子上再生成地板、天花板、墙体（只生成朝向非地板格的一面墙），组成一个大 VBO。地面高度沿 X 方向分段线性变化，形成**上坡—平地—下坡**的连续坡道，相机高度平滑跟随地面，不会掉出地面或穿出天花板。

- 走廊：随机游走生成，呈多条长直段与转角，远多于 6 条走廊；
- 分支：房间开凿 + 额外连接产生多处三向/四向岔口，并存在环路；
- 碰撞：相机以 0.32 半径做四角采样，分 X/Z 轴滑动，不能穿墙、不能穿模。

### 2. 程序化纹理（无外部贴图）

`shaders/scene.frag` 用世界坐标和哈希值噪声实时生成三种表面：

- **墙纸**：病态黄绿色 + 竖直条纹 + 分形污渍 + 稀疏重复斑点，模拟「到处都一样」的压迫感；
- **地毯**：棕褐色 + 值噪声斑驳 + 淡淡的方格脏痕；
- **天花板**：灰白吸音板 + 深色接缝 + 细颗粒噪声；每个灯位附近叠加明亮的荧光亮斑。

### 3. 光照与雾

场景中按网格间隔放置荧光灯，每盏对应一个点光源（运行时传入 uniform，最多 16 个），按 `1/(1+0.12d+0.03d²)` 距离衰减，并叠加灯下的近距离光晕；环境光压得很低。雾使用指数平方 `1-exp(-(density*d)²)`，配合暗绿色雾色，营造看不到尽头的纵深。

### 4. 交互与 HUD

第一人称相机（WASD + 鼠标视角，ESC 退出）。窗口标题栏每 0.5 秒刷新当前 FPS 与相机坐标 `(x, y, z)`。右上角以正交投影叠加俯视小地图：浅色格为可走区域，红点为玩家实时位置。

---

## 三、低恐氛围设计（逐项设计意图）

| 设计 | 具体做法 | 设计意图 |
|---|---|---|
| 单调重复的墙纸 | 全场景统一黄绿条纹 + 稀疏重复斑点 | 视觉上的「似曾相识」制造潜意识不安，而非用血腥惊吓 |
| 昏暗且不均的照明 | 极低环境光 + 间隔点光 + 灯下光晕 + 明暗过渡 | 亮处与暗处对比，让远处的黑暗成为想象空间 |
| 荧光灯轻微闪烁 | 每盏灯以不同频率不规则减亮（强度 0.35，非全屏强闪） | 老旧设施的疲惫感，暗示「这里不该有人维护」 |
| 指数平方雾 | 远处融入暗绿雾色，视距受限 | 看不到尽头，走廊仿佛无限延伸，强化迷失感 |
| 地毯脏污与方格痕 | 值噪声斑驳 + 网格脏痕 | 长期无人清洁的痕迹，暗示空间被遗弃 |
| 空间无限重复感 | 网格化随机布局 + 相同纹理 everywhere | 后室核心意象：熟悉却永远走不出去的办公空间 |
| 上坡/下坡的轻微失真 | 地面高度分段变化，相机高度平滑跟随 | 熟悉空间里出现不合常理的坡度，产生微妙失衡感 |
| 俯视小地图 | 右上角实时显示玩家位置 | 给玩家「被观察/可定位」的冷静理性外壳，与实际迷失形成反差 |

以上设计均不含突然全屏强闪、血腥、肢体或强恐元素。

---

## 四、截图（6 张）

`screenshots/scene_1.png` ~ `scene_6.png`，来自不同区域、不同朝向与光照条件（亮灯走廊、转角、坡道附近、暗区等），画面中可见第一人称视角、墙纸/地毯/荧光灯、雾效与右上角小地图。

> 说明：本仓库的 `screenshots/` 由 `tools/render_preview.py` 以软件光线投射方式按同一套布局/纹理算法生成，用作预览。若在支持直接运行 exe 的机器上执行 `Backrooms.exe --capture`，会生成由真实 OpenGL 管线渲染的同名截图覆盖它们，效果最佳。

辅助工具：
- `tools/verify_layout.py`：复现布局算法并校验连通性、走廊数、分支、坡道、灯数（30 个种子全部通过）；
- `tools/render_preview.py`：软件预览渲染器。
