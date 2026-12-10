# QGC 二次开发说明

| 项目 | 当前工程信息 |
|---|---|
| 工程／分支 | `qgroundcontrol_viewer3d`／`SecDev/rouke` |
| 产品应用 | `Custom-QGroundControl` |
| 主要实现 | Qt 6、C++20、QML、MAVLink 2、GStreamer、Android JNI／POSIX 串口 |
| 产品代码目录 | `custom/`；模块目录与原生 `src/` 对应 |
| 源码核对日期 | 2026-12-10，包含当前工作区实现 |

## 功能模块导航

| 功能分组 | 模块入口 | 具体功能 |
|---|---|---|
| 三维场景 | [3.1 Viewer3D 地图加载、外部模型配准与飞行任务显示](#viewer3d) | OSM／外部模型／Google 三种地图源，模型原点、单位、朝向及飞行器高度怎样对齐 |
| 视频显示 | [3.2 双路 RTSP 视频、PIP 主辅画面切换与 Android 硬件解码](#video) | A8 Mini 与 Rouke 的实际视频规格、新载荷硬解格式兼容性、首帧和断流恢复、主画面联动 |
| A8 相机 | [3.3 SIYI A8 Mini 在线查询、CH7～CH10 遥控、变倍与拍摄控制](#a8) | SDK 请求与回执、CH7／CH8 姿态输入、CH9 变倍、CH10 回中／俯视、倍率确认及相机状态 |
| Rouke 载荷 | [3.4 Rouke 相机参数、CH11～CH14 云台控制、设备校时与 MAVLink 53022 通信](#rouke) | 四页设置、参数写后回读、三轴方向与速度档位、CH14 回中、53022 封装及设备校时 |
| 本地媒体 | [3.5 双路照片与录像的本地保存、分段和 Android 图库发布](#media) | 相机 SD 文件与 QGC 本地文件的来源，截图、录制、文件完成及公共图库发布过程 |
| 云台姿态 | [3.6 MAVLink 云台控制权、回中／俯视与 Lock／Follow 模式同步](#gimbal) | CH10 与界面共用的姿态动作、控制权获取、命令确认和实际模式回读 |
| 遥控输入 | [3.7 UniRC SDK 接入、CH1～CH16 通道分发与图传质量遥测](#unirc) | UART2／Bluetooth 接入、SDK 帧格式、完整通道映射、输入有效期及图传质量字段 |
| 航向显示 | [3.8 飞行器航向与云台世界方位角的双罗盘显示](#compass) | 航向来源、云台参考系转换、角度有效期和跨越正北时的连续显示 |
| 电源与燃料 | [3.9 电源测量、燃料余量、燃料电池控制及故障监测](#power) | 电压档位、母线告警、FCS 启停事务、事件确认及机载电脑扩展遥测 |
| 距离感知 | [3.10 十方向测距显示、近距阈值设置与告警提示](#radar) | DISTANCE_SENSOR（ID 132）方向映射、厘米转米、可见条件及距离阈值比较 |
| 通信与初始化 | [3.11 local／4G 链路切换、遥控转发、CH15 模式控制与初始化资源加载](#comms) | 端点与视频 URL 联动、ID70、Hold／Return、缓存与强制下载、Android USB 串口 |
| 飞控集成 | [3.12 PX4 固件插件、飞行模式与设备设置页面定制](#px4) | 固件工厂如何选型，普通／高级设备页怎样生成，工具栏和参数元数据怎样接入 |
| 配置与界面 | [3.13 设置持久化、相机栏展开联动、页面自适应与中文翻译](#settings) | 多入口共享 Fact、草稿与确认值、相机栏折叠／展开、控件布局和翻译资源 |

**数值与单位约定。** `[]` 表示包含端点，`()` 表示不含端点；通道值为遥控 SDK 提供的 PWM 数值。Fact 默认值用于未保存该键的配置，代码回退常量用于对应的异常配置分支；设备已确认值由回执或遥测更新。

---

<a id="progress"></a>

## 1. 功能与数据链路总览

**产品功能矩阵。** 原生 Vehicle、Fact、LinkManager、VideoReceiver 提供基础对象，CustomPlugin 组装下列产品模块。

**从一次操作理解整体结构。** 例如点击 Rouke 相机栏的拍照按钮，QML 将操作交给相机 Manager，Manager 组织设备命令，由协议控制器打包并通过 UDP 发给机载电脑，再由设备端路由到载荷。载荷回执沿接收链返回后，控制器更新确认状态，界面随属性变化显示结果。同一时刻，视频接收器持续处理 RTSP 画面；如果开启本地照片保存，Manager 还会从对应视频项发起抓图。控制回执和视频帧因此分别产生状态，再由相机栏集中呈现。

| 模块 | 具体开发功能 | 输入与输出 | 核心对象 |
|---|---|---|---|
| Viewer3D | OSM 建筑、外部模型导入、WGS84 配准、飞行器与任务叠加、Google 3D 页面 | 文件／地理参数＋Vehicle／任务 → Quick3D 或 WebEngine 场景 | `CustomViewer3DManager`、`External3DMapManager` |
| 双视频／PIP | 两路 RTSP、主辅画面切换、尺寸拖动、相机栏自动对应、Android 硬解和逐路恢复 | RTSP → RTP／解复用／parser／decoder／sink → 视频项 | 原生 `VideoManager`、`DualVideoManager`、解码适配器 |
| A8 Mini | CH7／CH8 手动姿态检测、CH9 变倍、CH10 回中／俯视、能力查询、拍照／录像及 SD 状态 | UDP SDK 帧 → 相机状态；Video 1 → 本地媒体 | `SiyiSdk`、`GimbalControlManager` |
| Rouke | 图像源、对焦、回中、拍照／录像、11 项参数、TOF 距离、CH11／CH12／CH13 三轴速度、CH14 回中、设备校时、程序退出 | 53022 外层＋JSON 内层 → 机载电脑／载荷；Video 2 → 本地媒体 | `RoukeProtocol`、`RoukePayloadController`、`RoukeControlManager` |
| 本地媒体 | 双路照片、录像分段、文件归属、容量清理、Android 图库发布 | video item／receiver → 文件 → MediaStore | `GimbalMediaSessionPolicy`、`AndroidMediaLibrary` |
| 云台姿态／模式 | 控制权、共享回中／俯视、CH10 交替、Lock／Follow 读写 | MAVLink 云台遥测／命令、A8 模式 SDK → 姿态与模式确认 | `GimbalCenterCoordinator`、`GimbalModeController` |
| UniRC | UART2／Bluetooth、16 通道输入、CH7／CH8 姿态检测、CH9 变倍、CH10 姿态、CH11～CH14 Rouke、CH15 模式事件、图传质量 | SDK `0x42/0x44` → 动作策略和链路状态 | `UniRcChannelController`、`UniRcChannelPolicy`、`UniRcLinkStatus` |
| 双罗盘 | 飞行器航向、云台世界方位角、跨北连续及主画面适配 | 车辆姿态／云台状态 → 世界参考系方位角 | `GimbalHeadingTelemetry`、`GimbalAzimuthProvider` |
| 电源与燃料 | 电池测量、燃料余量、母线告警、FCS 控制／监测、机载电脑扩展遥测 | 原生 Fact、ID61000～61003、EVENT（ID 410）、14602 UDP → 工具栏／详情／告警 | `FuelCellControllerManager`、`FuelCellMonitorManager`、`FuelCellTelemetry` |
| 距离提示 | 十方向距离、阈值设置、近距告警 | `DISTANCE_SENSOR`（ID 132） → 距离 Fact → 方向指示 | `VehicleDistanceSensorFactGroup`、`ProximityRadar*` |
| local／4G | 方案自动断接、A8 URL 联动、4G ID70、CH15 Hold／Return | SDK／心跳 → 固定 4G 对端上的 ID70／ID11 | `FlyViewLinkController`、`UniRcOverrideController` |
| 初始化资源／USB | 飞控元数据和翻译缓存、强制更新、Android USB 授权及热插拔 | 组件 URI／CRC、HTTP(S)／MFTP、USB 设备 → 初始化与串口 | `ComponentMetadataCache`、Java USB overlay |
| 产品设置 | PX4 模式／设备页、Fact 持久化、相机折叠栏、响应式设置、中文 | JSON／QSettings／运行状态 → 页面与业务参数 | `CustomFirmwarePlugin`、SettingsGroup、QML |

**数据流总图。** 控制、遥控输入和视频按各自对象形成处理链，界面通过属性和信号汇集状态。

<a href="docs/assets/custom-development/diagrams/01-product-dataflow.svg"><img src="docs/assets/custom-development/diagrams/01-product-dataflow.svg" alt="产品控制、设备通信与视频显示总览" width="50%" /></a>

---

<a id="architecture"></a>

## 2. 架构与集成

<a id="custom-file-tree"></a>

### 2.1 模块目录与分层

**目录职责。** 产品类、原生同名覆盖实现、QML 和平台资源按模块组织。下列目录是功能的主要定位入口。

```text
custom/
├─ CMakeLists.txt                    源码／QML 模块／平台 overlay／测试目标
├─ cmake/CustomOverrides.cmake       产品名、依赖提交、构建开关
├─ custom.qrc                       QRC alias、页面覆盖、JSON 和模型资源
├─ src/
│  ├─ CustomPlugin.*                对象创建、信号接线、QML 暴露和退出清理
│  ├─ Viewer3D/                     三维后端、配准、导入和场景
│  ├─ VideoManager/                 第二路视频、解码格式和恢复策略
│  ├─ Gimbal/                       A8／Rouke 协议、动作、参数、媒体和姿态
│  ├─ Android/                      UniRC 协议／串口／蓝牙、媒体 JNI
│  ├─ Comms/                        local／4G 连接、UDP、ID70 与 CH15
│  ├─ FuelCellController/           FCS 控制请求和状态数据
│  ├─ FuelCellMonitor/              监测快照、事件和告警过程
│  ├─ FuelCellTelemetry/            机载电脑 UDP 扩展遥测
│  ├─ Settings/                     本地 Fact 配置和迁移
│  ├─ Vehicle/ComponentInformation/ 组件元数据上下文与缓存
│  ├─ Utilities/FileSystem/         下载器、翻译缓存、网络更新策略
│  ├─ FirmwarePlugin/              固件工厂、模式、工具栏和能力
│  ├─ AutoPilotPlugin/              PX4 设备设置组件
│  ├─ MAVLink/                      团队头文件编译接口
│  ├─ FlightDisplay/                PIP、相机栏、设置弹层和罗盘
│  ├─ QmlControls/                  电源／燃料／距离／图传公共控件
│  └─ UI/                          应用设置及工具栏入口
├─ android/src/                     Java USB Host 和 MediaStore overlay
├─ translations/                    产品 TS 文案和提取工具
├─ test/                            协议、状态机、布局和集成验证
└─ tools/                           ADB／SSH 日志采集
```

| 实现层 | 保存的数据／职责 | 代表类 |
|---|---|---|
| Settings／Fact | 配置类型、范围、默认值及 QSettings 持久化 | `GimbalControlSettings`、`VideoCustomSettings` |
| QML | 控件布局、用户输入、未提交草稿、已确认状态呈现 | `RoukeCameraParameter`、`FlyViewLinkSettings` |
| Manager／Controller | 会话、队列、命令等待、输入调度、资源生命周期 | `RoukePayloadController`、`FuelCellControllerManager` |
| Policy | 无设备 I/O 的映射公式、阈值、状态转换 | `UniRcChannelPolicy`、`UniRcFlightModePolicy` |
| Protocol／SDK | 消息字段、字节序、CRC、分片及收发 | `RoukeProtocol`、`SiyiSdk`、`UniRcProtocol` |
| Provider／FactGroup | 遥测有效性、单位及参考系转换、供 QML 绑定的值 | `GimbalAzimuthProvider`、原生 Vehicle FactGroup |
| 平台适配 | JNI、POSIX 串口、GStreamer／MediaCodec、USB Host | `AndroidMediaLibrary`、`UniRcSerialPort` |

**一次配置修改如何生效。** 以云台最大速度为例，JSON 元数据规定输入范围与默认值，SettingsGroup 把这个设置创建成一个 Fact。Fact 是带有数值、类型、单位和变更通知的配置对象，设置页编辑的是它，云台控制器读取的也是它。数值改变后会保存到本地配置，同时通知控制器使用新的速度上限；后续遥控通道样本再按这个上限换算。因此两个设置入口只要绑定同一 Fact，就能即时看到同一个值。

**界面与业务对象怎样配合。** QML 保存输入框中的编辑草稿、当前选中的页面和控件展开状态；Manager／Controller 保存设备在线状态、等待中的请求、确认参数和定时任务。用户收起相机栏时，改变的是页面可见性，已经建立的收包、遥控输入和校时任务继续由后端对象处理。这样的分工让页面只负责表达操作和状态，协议时序集中在 C++ 对象中。

### 2.2 构建接入与对象生命周期

**构建链。** 根 CMake 先加载原生 `CustomOptions`，随后加载产品 `CustomOverrides.cmake` 和 `custom/CMakeLists.txt`。后者收集 C++、资源、QML 模块及原生复用源，加入主应用目标；同名覆盖实现将原生 `.cc` 标为 `HEADER_FILE_ONLY`，使用 custom `.cc` 和原生声明。

| 构建入口 | 具体作用 |
|---|---|
| [CustomOverrides.cmake](custom/cmake/CustomOverrides.cmake) | 设置应用名、PX4 Factory 选择、MAVLink pin、测试开关 |
| [custom/CMakeLists.txt](custom/CMakeLists.txt) | `CUSTOMHEADER/CUSTOMCLASS`、源码收集、库依赖、QML 类型、Android overlay 及专项测试 |
| `Custom.Widgets`／`Custom.FlightDisplay` | 声明产品公共控件、PIP、相机选择器、相机按钮与图标等 QML 类型 |
| [custom.qrc](custom/custom.qrc) | 原生路径覆盖 alias、Settings JSON、图标、字体和三维资源 |
| `Custom.FuelCell` | CustomPlugin 运行时注册 FCS 类型、`FuelCellTelemetry` 和 `FuelCellTelemetrySettings` 单例 |

**CustomPlugin 生命周期。** 业务对象由 `_ensure...()` 方法惰性创建，getter 与 `init()` 共用实例。初始化创建设置、三维、燃料、云台、相机、UniRC 和视频对象，并连接跨模块信号。

**视频网络代理。** 启用 GStreamer 的构建中，构造器在视频初始化前设置 `GIO_USE_PROXY_RESOLVER=dummy`，使 GStreamer/GIO 直接连接目标。环境变量 `QGC_GST_USE_SYSTEM_PROXY` 为 `1`、`true`、`yes` 或 `on` 时使用环境或系统代理解析方式。地图和文件下载使用 QtNetwork，其代理设置单独管理。

| 生命周期阶段 | 方法／信号 | 执行内容 |
|---|---|---|
| local 连接初始化 | `init()` → `DefaultCommunicationLinkInstaller::ensureInstalled()` | 保存连接数 `count=0` 时创建 local UDP：本地端口 `14550`，对端 `192.168.144.125:14550`，`auto=false`、`high_latency=false`；已有连接按保存配置加载 |
| QML 类型／翻译 | `init()`、`qmlRegister*()` | 注册模型和控制器类型，按 locale 加载 custom 翻译 |
| 业务组装 | `_ensure...Settings/Manager/Controller()` | 创建 Fact 与消费者，连接 Video 2、媒体、云台、UniRC 与 4G 路由 |
| 页面引擎 | `createQmlApplicationEngine()` | 安装 `CustomOverrideInterceptor` |
| 视频显示接入 | `createVideoSink()` | 根据 receiver 归属绑定 Video 1／A8、Video 2／Rouke，安装分辨率探针与恢复观察器 |
| 常态运行 | socket／Vehicle 消息、QTimer、Fact 变化 | 更新参数、动作、遥测与 QML 属性 |
| 退出 | `aboutToQuit`／`cleanup()` | 停止输入与 RC 输出、释放链路、收尾本地录像及第二路视频、解除资源和翻译监听 |

<a id="qml-integration"></a>

### 2.3 QML 路径覆盖与 Android 平台包

**QML URL 覆盖。** `CustomOverrideInterceptor` 为原生 QML、JavaScript、qmldir 和资源 URL 查找 `/Custom` 下的同路径资源。支持 `/qml/`、`/qt/qml/`、`/QGroundControl/` 形式；QRC alias 确定资源可达路径，QML 模块 URI 确定类型可见性。

| 页面接入项 | 飞行视图设置页示例 |
|---|---|
| 源文件 | `custom/src/UI/AppSettings/FlyViewSettings.qml` |
| QRC prefix | `/Custom/qml` |
| QRC alias | `QGroundControl/AppSettings/FlyViewSettings.qml` |
| 最终加载 URL | `qrc:/Custom/qml/QGroundControl/AppSettings/FlyViewSettings.qml` |

**Android overlay。** CMake 将根 `android/` 模板复制到构建目录，再按路径叠加 `custom/android/`，生成 Android 包源。平台入口如下。

| 文件／接口 | 实现能力 |
|---|---|
| [QGCUsbSerialManager.java](custom/android/src/org/mavlink/qgroundcontrol/QGCUsbSerialManager.java) | USB 发现、授权、串口打开、异步 I/O 与 native 回调 |
| [QGCCustomMediaLibrary.java](custom/android/src/org/mavlink/qgroundcontrol/QGCCustomMediaLibrary.java) | MediaStore 公共媒体发布、待完成条目恢复及容量管理 |
| [AndroidMediaLibrary.cc](custom/src/Android/AndroidMediaLibrary.cc) | C++ 与 Java 媒体服务的 JNI 桥接 |
| [UniRcSerialPort.cc](custom/src/Android/UniRcSerialPort.cc) | `/dev/ttyHS2` 的 POSIX 非阻塞串口与 Qt 事件循环接入 |

### 2.4 原生接口与产品状态

**原生复用点。** 产品业务通过以下接口进入原生对象模型。

| 原生接口 | custom 使用方式 |
|---|---|
| `LinkManager`／`LinkInterface`／`MAVLinkProtocol` | 动态连接、帧路由、选定链路发送；原生链路生成 Vehicle |
| `Vehicle`／`VehicleLinkManager`／`FirmwarePlugin` | 活动目标、飞行模式映射、主链路、协议命令与状态反馈 |
| `Vehicle::fuelCellEventReceived`／`addFuelCellMessage()`、`MainWindow.qml::syncFuelCellAlerts()` | 燃料电池 EVENT（ID 410）分发、消息列表和 UI 告警同步 |
| `VideoManager`／`VideoReceiver`／`GstVideoReceiver` | 主路生命周期、统一 receiver 状态、GStreamer 播放与录制支路 |
| `ParameterManager`／`Fact`／`SettingsGroup` | 飞控参数、产品本地设置及 QML 元数据控件 |
| `ComponentInformationManager`／文件下载器 | 飞控资源身份、事件说明、翻译上下文与持久缓存 |
| `QmlObjectListModel`／`PlanMasterController` | 多车辆、任务项及三维场景对象绑定 |

**状态判据。** 各模块的“在线／就绪”由本模块输入建立，具体时限集中在对应章节。

| 状态 | 确认来源 | 主要使用方 |
|---|---|---|
| 飞控控制路由有效 | 所选链路的飞控心跳、SYSID／COMPID 和活动 Vehicle 链路归属 | ID70、CH15、飞行状态 |
| A8 SDK 在线 | SDK 请求后的合法设备回包 | A8 相机动作及能力查询 |
| Rouke 载荷在线 | 匹配的 53022 内层信封／载荷心跳 | Rouke 相机动作、参数、云台与校时 |
| 视频已显示 | decoder／sink 首帧和 receiver 状态 | 视频画面、本地截图及录像会话 |
| UniRC 通道有效 | 合法 `0x42` 帧及 350 ms 新鲜度 | 遥控动作及 4G 转发 |
| FCS 设备有效 | 新鲜 ID61001 且 CAN connection state=1 | FCS 控制、SOC 和设备状态 |

**QML 对象访问。** `QGroundControl.corePlugin` 暴露 `viewer3DSettings`、`external3DMapManager`、`dualVideoManager`、`gimbalControlManager`、`roukeControlManager`、`gimbalCenterCoordinator`、`gimbalModeController`、`gimbalAzimuthProvider`、`uniRcChannelController`、`flyViewLinkController`、`fuelCellController`、`fuelCellMonitor` 以及设置组属性。页面用这些实例的属性和通知信号建立绑定。

---

<a id="modules"></a>

## 3. 功能模块与参数

---

<a id="viewer3d"></a>

### 3.1 Viewer3D 三维飞行视图

#### 3.1.1 功能组成与地图源选择

**三维飞行场景。** “应用设置 → 飞行视图 → 3D View”配置场景；飞行工具条的“3D View / Fly”切换三维与二维页面。场景使用 Qt Quick3D，把地图、飞行器姿态和任务路径放入同一地理参考系。

**从地图文件到飞行画面。** 打开三维视图后，程序先确定地图来源：OSM 文件提供建筑轮廓与高度，外部模型提供已经制作好的三维场景，Google 分支则由内嵌网页绘制在线地图。OSM 与外部模型分支把地理位置转换成场景坐标，再叠加飞行器模型和任务航线。飞控位置、姿态更新时，模型的位置和朝向随之更新；任务模型提供航点和航段，三维视图据此生成可见几何。

| 功能 | 输入与实现 | 输出及生效条件 |
|---|---|---|
| OSM 建筑场景 | `OsmParser` 解析节点、建筑轮廓、层数和高度，`CityMapGeometry` 生成建筑网格；原生瓦片组件生成地表纹理 | 本地建筑、地表、飞行器、航点和航段；需要指定 OSM 文件，在线地表由所选瓦片源提供 |
| 外部三维模型 | OBJ/glTF/GLB 使用 `RuntimeLoader`；Quick3D QML 使用 `Loader3D` | 根据 WGS84 原点、模型单位和北向配准，与本地飞行器、任务共用坐标基准 |
| 模型格式转换 | FBX/DAE/STL/PLY 经 Qt Balsam 转为 Quick3D QML | 转换成功后把生成的 QML 路径写入模型文件 Fact |
| Google 3D 地图 | `Google3DMapView` 生成 Google Maps JavaScript 页面并交给 WebEngine | 独立在线地图页面，使用 API Key 与网络；此页面的内容由 WebEngine 绘制 |
| 车辆和任务叠加 | 原生 Vehicle 坐标、姿态、Home 与 `PlanMasterController` 任务模型 | OSM／外部模型分支显示 F450 模型和任务几何；Google 分支使用自身页面 |

**地图源优先级。** `useGoogle3DMapSource=true` 选择 Google；否则 `useExternal3DMapSource=true` 选择外部模型；两者均为 false 时选择 OSM。Google 页面构建依赖 `WebEngineQuick`，相应构建能力未启用时加载 `Google3DMapUnavailable.qml`。

<a href="docs/assets/custom-development/diagrams/02-viewer3d-loading.svg"><img src="docs/assets/custom-development/diagrams/02-viewer3d-loading.svg" alt="Viewer3D 地图源选择与场景生成" width="50%" /></a>

#### 3.1.2 加载流程、对象与生命周期

**视图生命周期。** `Viewer3D.qml::open()` 启用 Manager Loader 并设置 `isOpen`；Manager 和场景均完成加载后，`_bindLoadedView()` 完成对象绑定。`close()` 隐藏页面；关闭 `enabled` Fact 时同时停用 Manager Loader。`CustomViewer3DManager` 持有 `Viewer3DQmlBackend`、`OsmParser`，并注册 `QGroundControl.Viewer3D/Viewer3DManager` 及坐标、建筑、地形类型。

| 阶段 | 入口 | 具体处理与发布内容 |
|---|---|---|
| 解析 OSM | `CityMapGeometry::setOsmFilePath()` / `loadOsmMap()` → `OsmParser::parseOsmFile()` | 原生 `OsmParserThread` 读取文件，完成后发布地图边界、GPS 参考点和 `mapChanged` |
| 生成建筑 | `OsmParser::buildingToMesh()` | 建筑高度优先使用 `height`，其次使用 `levels × buildingLevelHeight`；对外轮廓及内孔三角化，生成屋顶、底面和墙面；无高度信息的建筑跳过网格生成 |
| 提交几何 | `CityMapGeometry::updateViewer()` | 将顶点数据提交给 `QQuick3DGeometry` |
| 生成地表 | `Viewer3DTerrainTexture` → `Viewer3DTerrainGeometry::updateEarthData()` / `buildTerrain_2()` | 下载并拼接瓦片纹理，根据 ROI 与瓦片数量生成地表顶点、法线和 UV |
| 导入模型 | `External3DMapManager::importModelFile()` | 直接格式更新文件 Fact；转换格式执行 `_startBalsamConversion()`，成功后 `_completeBalsamConversion()` 写入生成文件 |
| 绑定原点 | `Viewer3DQmlBackend::init()` / `_restoreBestGpsRef()` | 监听模型设置、OSM `gpsRefChanged` 和活动 Vehicle；依次采用有效外部模型原点、OSM 参考点、车辆坐标；外部模型模式固定采用模型原点 |
| 更新车辆 | `Repeater3D` → `Viewer3DVehicleItems` / `DroneModelDjiF450` | 每架 Vehicle 独立创建模型与任务控制器，位置、姿态、飞行状态驱动模型与桨叶 |
| 更新任务 | `addMissionItemsToListModel()` / `addSegmentToMissionPathModel()` | 任务集合、参考点或 Home 改变时重建航点和航段；当前接受 Waypoint、RTL、Takeoff、ROI 及对应兼容命令 |

**外部模型转换。** Balsam 按 `QGC_VIEWER3D_BALSAM` 环境变量、应用目录、Qt Kit `bin`、PATH 的顺序定位；同一时刻运行一个转换任务。输出目录为应用数据目录下的 `Viewer3DExternalMaps/<名称>_<路径哈希>/`。OBJ 的 MTL 与纹理使用相对路径关联，`importingChanged` 和 `lastImportStatusChanged` 将任务状态返回设置页。

**任务指令到三维图元。** `Viewer3DVehicleItems::isItemAcceptable()` 当前接受以下命令编号；任务入口海拔和地图参考点共同确定图元高度。

| MAVLink 任务命令编号 | 指令语义 | 三维任务处理 |
|---|---|---|
| 16 | `MAV_CMD_NAV_WAYPOINT` | 普通航点及相邻航段 |
| 20 | `MAV_CMD_NAV_RETURN_TO_LAUNCH` | RTL 点，按返回起飞点逻辑标识 |
| 22 | `MAV_CMD_NAV_TAKEOFF` | 起飞任务点 |
| 195 | `MAV_CMD_DO_SET_ROI_LOCATION` | 指定兴趣点位置 |
| 201 | `MAV_CMD_DO_SET_ROI` | 兼容的 ROI 指令 |

**在线地图刷新。** Google 页面中心优先取活动车辆，其次取二维地图中心。`reloadGoogle3DMap()` 经 150 ms 单次定时器合并请求；加载签名相同则复用页面。页面打开和活动车辆切换会重新评估中心，位置遥测用于场景输入而非逐帧重建网页。

#### 3.1.3 设置键、默认值和单位

**设置持久化。** 以下键属于 `Viewer3D` 分组，定义见 [Viewer3D.SettingsGroup.json](custom/src/Viewer3D/Viewer3D.SettingsGroup.json)。数值 Fact 的 JSON 未另设 min/max；地理坐标有效性由 `QGeoCoordinate::isValid()` 判断，显示模型的两个比例项各钳位到至少 `0.000001`。

| Fact 键 | 类型／默认值 | 单位与具体用途 |
|---|---|---|
| `enabled` | bool／false | 开启三维入口及其 Manager |
| `useGoogle3DMapSource` | bool／false | Google 在线地图优先选择开关 |
| `google3DMapsApiKey` | string／空 | 页面调用 Google Maps JavaScript API 的密钥 |
| `useExternal3DMapSource` | bool／false | 外部模型地图选择开关 |
| `external3DMapFilePath` | string／文件选择占位值 | 导入后的 OBJ/glTF/GLB 或 Quick3D QML 路径 |
| `external3DMapOriginLatitude` | double／0 | WGS84 纬度，deg，合法地理纬度为 −90～90 |
| `external3DMapOriginLongitude` | double／0 | WGS84 经度，deg，合法地理经度为 −180～180 |
| `external3DMapOriginAltitude` | double／0 | 模型原点 AMSL 海拔，m |
| `external3DMapUnitToMeters` | double／0.01 | m/unit；厘米制模型为 0.01，米制模型为 1 |
| `external3DMapScale` | double／1 | 模型单位换算后的附加比例，无量纲 |
| `external3DMapYaw` | double／0 | deg，绕场景 Z 轴旋转；0° 对应模型 +X 向东、+Y 向北 |
| `osmFilePath` | string／文件选择占位值 | 本地 OSM 数据文件 |
| `buildingLevelHeight` | double／3 | m，用于 `levels` 层数到建筑高度的换算 |
| `altitudeBias` | double／0 | m，统一作用于飞机、航点、航段的显示高度偏移 |

#### 3.1.4 ENU 坐标、场景尺度与高度换算

**地理配准。** `GeoCoordinateType` 将 WGS84 坐标转成以参考点为原点的局部 ENU（East、North、Up）坐标。Quick3D 采用 **10 场景单位／m**，外部模型与车辆、任务使用相同尺度。

**原点、比例和朝向分别解决什么问题。** 原点回答“模型中的零点位于地球上的哪里”，单位比例回答“模型中的一个长度单位代表多少米”，yaw 回答“模型的北向应怎样旋转到场景北向”。例如米制模型通常使用 `unitToMeters=1`；厘米制模型使用 `0.01`，再统一换成每米 10 个场景单位。外部模型原点海拔为 100 m、飞行器 AMSL 海拔为 120 m 时，模型中的飞行器高度先计算为 20 m，再叠加配置的高度偏移。这些量一致后，建筑、飞行器和任务点才使用同一套空间基准。

| 计算对象 | 计算式 | 输入含义 |
|---|---|---|
| 模型场景缩放 | `max(0.000001, unitToMeters) × max(0.000001, userScale) × 10` | `unitToMeters` 将建模单位转换为米，`userScale` 为附加比例 |
| 外部模型车辆高度 | `(vehicleAMSL − originAMSL + altitudeBias) × 10` | 飞控绝对海拔减去模型原点绝对海拔 |
| 外部模型任务高度 | `(amslEntryAlt − originAMSL + altitudeBias) × 10` | 任务入口绝对海拔与同一模型原点配准 |
| 北向校正 | `georeferencedModelRoot.eulerRotation.z = external3DMapYaw` | 地图几何旋转，车辆与任务继续由 ENU 数据驱动 |

外部模型模式下，车辆 `altitudeAMSL.value` 为 NaN 时使用 `altitudeRelative.value`，后者也为 NaN 时使用 `0 m`。任务项 `amslEntryAlt` 不存在或为 NaN 时使用该项 `altitude.value`，后者也为 NaN 时使用 `0 m`。显示高度再加 `altitudeBias`，乘以每米 `10` 个场景单位。模型原点 `0,0` 表示赤道与本初子午线交点；纬经度合法性由 `QGeoCoordinate::isValid()` 判断，文件加载状态由 `RuntimeLoader` 或 `Loader3D` 提供。

**仓库模型样例。** [ExternalWGS84_UE5_MapSample](custom/src/Viewer3D/ExternalWGS84_UE5_MapSample/README.md) 使用米制 ENU，原点为 `37.4456°，−122.1616°，9.0 m AMSL`，单位比例和附加比例均为 1，yaw 和高度偏移均为 0。配套 JSON 列出这些导入参数；模型样例独立存放于源码目录。

#### 3.1.5 代码入口

| 功能 | 源码定位 | 关键职责 |
|---|---|---|
| 页面与启停 | [Viewer3D.qml](custom/src/Viewer3D/Viewer3DQml/Viewer3D.qml)、[FlyView.qml](custom/src/FlightDisplay/FlyView.qml) | 管理 Loader、可见状态及飞行页入口 |
| 设置与导入 | [Viewer3DSettings.cc](custom/src/Viewer3D/Viewer3DSettings.cc)、[External3DMapManager.cc](custom/src/Viewer3D/External3DMapManager.cc) | Fact、文件导入与 Balsam 进程 |
| 原点与解析 | [Viewer3DQmlBackend.cc](custom/src/Viewer3D/Viewer3DQmlBackend.cc)、[OsmParser.cc](custom/src/Viewer3D/OsmParser.cc) | 地理参考点与 OSM 数据转换 |
| 网格提交 | [CityMapGeometry.cc](custom/src/Viewer3D/CityMapGeometry.cc)、[Viewer3DTerrainGeometry.cc](custom/src/Viewer3D/Viewer3DTerrainGeometry.cc) | 建筑和地表 Quick3D Geometry |
| 场景及叠加 | [Viewer3DModel.qml](custom/src/Viewer3D/Viewer3DQml/Models3D/Viewer3DModel.qml)、[Viewer3DVehicleItems.qml](custom/src/Viewer3D/Viewer3DQml/Models3D/Viewer3DVehicleItems.qml)、[External3DMap.qml](custom/src/Viewer3D/Viewer3DQml/Models3D/External3DMap.qml) | 地图源 Loader、模型、任务几何与尺度 |
| 在线地图 | [Google3DMapView.qml](custom/src/Viewer3D/Viewer3DQml/Google3DMapView.qml) | HTML 生成、中心选择及 150 ms 加载合并 |

---

<a id="video"></a>

### 3.2 双视频、PIP 与 Android 硬件解码

#### 3.2.1 视频通道、接收对象和媒体归属

**双路独立管线。** Video 1 由原生 `VideoManager` 管理，Video 2 由 `DualVideoManager` 管理。两路分别拥有 receiver、decoder、sink 和显示项；`CustomPlugin::createVideoSink()` 按 receiver 的归属完成相机 Manager 与媒体接口的绑定。

| 通道 | 管理对象 | 默认视频源 | 相机及本地媒体归属 |
|---|---|---|---|
| Video 1 | 原生 `VideoManager` / 主路 `VideoReceiver` | `rtsp://192.168.144.25:8554/main.264` | A8 Mini，主路录像和截图 |
| Video 2 | `DualVideoManager` / 第二路 `VideoReceiver` | `rtsp://192.168.144.100:8554/live` | Rouke，第二路录像和截图 |
| PIP 容器 | `DualPipView` | 地图、Video 1、Video 2 | 选择一个主画面，其余分配至两个辅窗 |

**相机控制与视频状态。** receiver 的 `streaming/decoding` 描述媒体管线状态，相机 Manager 的在线状态来自各自控制协议。PIP 的交换操作改变显示位置，媒体所属通道、相机 SDK 对象及输出目录保持对应关系。

<a href="docs/assets/custom-development/diagrams/03-dual-video-pip.svg"><img src="docs/assets/custom-development/diagrams/03-dual-video-pip.svg" alt="双路视频接收、媒体归属与 PIP 联动" width="50%" /></a>

#### 3.2.2 配置参数与启动条件

**共享视频设置。** “应用设置 → 视频”和飞行视图右侧“设置 → 视频”直接读写同一组 Fact。RTSP 地址 1 为原生 `VideoSettings::rtspUrl`；地址 2 为 `VideoCustomSettings::secondaryRtspUrl`。地址编辑提交后，Fact 变化同时更新持久配置、另一处编辑页和对应接收器。通信方案切换对地址 1 的映射见 [3.11](#comms)。

| 设置键／属性 | 地址／配置值 | 具体作用与生效方式 |
|---|---|---|
| `Video/rtspUrl` | A8 Mini：`rtsp://192.168.144.25:8554/main.264` | 第一路视频地址；4G 方案切换为 `rtsp://119.45.168.211:52154/main.264`，切回 local 恢复左列地址；手动修改后按提交地址重新播放 |
| `Video/secondaryRtspUrl` | `rtsp://192.168.144.100:8554/live` | 第二路源地址；空字符串关闭第二路 |
| 原生 `Video/rtspTimeout` | A8 初始化值 20 s；已保存且大于 20 s 的值保留 | `installA8MiniDefaults()` 在配置版本低于 4 且第一路 URL 为 `rtsp://192.168.144.25:8554/main.264` 时，将低于 20 s 的超时值设为 20 s；用于源超时和首帧等待计算 |
| 原生 `Video/lowLatencyMode` | Android A8：`true` | 第一路 URL 为 `rtsp://192.168.144.25:8554/main.264`、本地尚未保存此键时启用；已有设置按保存值；修改后重建管线并保留暂停状态 |
| `GimbalControl/mavlinkAutoVideoStream` | false | 关闭时由 `shouldFilterMavlinkMessage()` 过滤 `VIDEO_STREAM_INFORMATION`（ID 269），视频源由手工 Fact 控制；修改后重启 |
| `GimbalControl/forceAndroidH265HardwareDecoder` | true | 同时配置 Android H.264/H.265 厂商 MediaCodec 选择策略；修改后重启 |

**第二路启动判定。** 原生视频来源为 RTSP、视频总开关开启、第二路 URI 非空、没有与主路重复占用同一 URI，并且窗口及视频显示项具备渲染资源时启动第二路。`hasVideo` 表示配置可用于布局；首帧是否到达由单独的管线进展信号表示。

**RTSP 接收参数。** `rtspsrc` 的 jitter latency 为 25 ms，传输协议协商允许 UDP 单播、UDP 组播和 TCP interleaved RTP。网络传输方式由 RTSP 会话协商，视频编码由 SDP 和压缩数据确定。

| 生命周期阶段 | 方法／信号 | 执行内容 |
|---|---|---|
| 计算期望状态 | `_refreshSettings()` | 汇总源类型、总开关、URI、低延迟参数及重复源检查 |
| 绑定窗口 | `initVideoItem()` | 保存实际窗口和 QML 视频项，订阅窗口销毁及场景图变化 |
| 创建媒体对象 | `_ensureReceiver()` | 经 CorePlugin 创建 receiver/sink，连接启停、尺寸、录像和错误信号 |
| 初始化图形资源 | `_scheduleRenderInitialization()` → `_finishRenderInitialization()` | 在窗口渲染生命周期完成初始化，再返回 GUI 线程推进管线 |
| 应用配置 | `_applyDesiredState()` / `_requestStop()` | 按“停止旧会话 → 停止完成 → 启动新会话”的顺序切换 URI |
| 标记管线代次 | `videoPipelineGenerationStarted` | 记录本代 URI 与 generation，重置 source／decoder／sink 首帧状态 |
| 确认接收与解码 | `onStartComplete` / `onStartDecodingComplete` | 更新流接收和解码状态，按实际媒体进展启动首帧看门狗 |
| 释放媒体绑定 | `videoObjectsAboutToBeReleased` → `videoObjectsReleased` | Rouke Manager 停止本地会话、解绑 receiver/sink，随后 `finalizeDetachedLocalMedia()` 收尾 |

主路 URI 的“配置中、启动中、活动中、释放中”状态由 `setPrimaryVideoReceiver()` 跟踪；停止后的 URI 保留窗口为 **1000 ms**，供第二路重复源检查使用。`PulledVideoResolutionProbe` 将协商后的真实尺寸分别送入两路本地媒体模块。

#### 3.2.3 A8 Mini、Rouke 视频规格与 Android 硬解兼容性

**两路视频的实际规格。** 下表汇总当前地址配置，以及 Standard-10inch_A2 遥控器（Android 13／API 33）的局域网播放实测。两路均记录到厂商 MediaCodec 输出图像和显示 sink 取得首帧；4G 地址来自当前链路方案配置。

| 对比项 | A8 Mini：Video 1 | Rouke：Video 2 |
|---|---|---|
| 局域网 RTSP 地址 | `rtsp://192.168.144.25:8554/main.264` | `rtsp://192.168.144.100:8554/live` |
| 4G 方案 RTSP 地址 | `rtsp://119.45.168.211:52154/main.264` | 方案切换不修改第二路地址，仍使用 `Video/secondaryRtspUrl` 保存值 |
| 视频压缩编码 | **H.265／HEVC** | **H.264／AVC** |
| 分辨率 | **1920×1080** | **1280×720** |
| 帧率 | **25 fps** | **30 fps** |
| 编码 Profile／Level | Main profile、Main tier、Level 4；8 bit、4:2:0 | High profile、Level 3.1 |
| 网络封装与实测传输 | RTSP 会话；RTP 承载 H.265，UDP 单播；RTCP 配套传输控制信息 | RTSP 会话；RTP 承载 H.264，UDP 单播；RTCP 配套传输控制信息 |
| RTP 媒体类型 | `application/x-rtp, media=video, encoding-name=H265` | `application/x-rtp, media=video, encoding-name=H264` |
| RTP 时钟／负载编号 | `clock-rate=90000, payload=96` | `clock-rate=90000, payload=96` |
| QGC 解包、解析后的压缩格式 | `video/x-h265, stream-format=hvc1, alignment=au` | `video/x-h264, stream-format=avc, alignment=au` |
| Android 格式适配 | `h265parse` 将 `hvc1/AU` 转换为 Annex-B `byte-stream/AU` | `h264parse` 将 `avc/AU` 转换为 Annex-B `byte-stream/AU` |
| 交给 MediaCodec 的压缩 CAPS | `video/x-h265, stream-format=byte-stream, alignment=au, parsed=true` | `video/x-h264, stream-format=byte-stream, alignment=au, parsed=true` |
| 实测 Android MediaCodec | **`OMX.qcom.video.decoder.hevc`** | **`OMX.qcom.video.decoder.avc`** |
| 对应 GStreamer decoder | `amcviddec-omxqcomvideodecoderhevc`，插件 `androidmedia` | `amcviddec-omxqcomvideodecoderavc`，插件 `androidmedia` |
| 解码输出 | `GLMemory`、`RGBA`、`external-oes`，1920×1080@25 | `GLMemory`、`RGBA`、`external-oes`，1280×720@30 |
| 播放验证结果 | HEVC 硬解成功，显示首帧成功 | AVC 硬解成功，显示首帧成功 |

A8 的 URL 虽以 `.264` 结尾，实际 SDP 和视频数据为 **H.265**。`clock-rate=90000` 表示 RTP 时间戳每秒计数 90000 次，视频帧率分别为 25 fps 和 30 fps；`payload=96` 是本次会话的动态负载编号。更换载荷后，编码以 SDP 中的 `encoding-name` 和接收数据为准。

**现有硬解链路接收的格式。** 开启 `forceAndroidH265HardwareDecoder=true` 时，产品同时为 H.264、H.265 使用厂商 MediaCodec。CAPS 表示 GStreamer 元素之间传递的数据格式；`avc/hvc1` 使用长度前缀组织压缩 NAL 单元，`byte-stream` 使用 Annex-B 起始码，`alignment=au` 表示按完整访问单元提交图像数据。适配器转换这些压缩数据的组织方式，编码仍保持 H.264 或 H.265。

| 新载荷的编码 | 解包后可接入的压缩格式 | Android 硬解处理 | 接入要求 |
|---|---|---|---|
| H.264／AVC | `avc` 或 `avc3`，`alignment=au` | `qgcandroidh264hwdec → h264parse → byte-stream/AU → 厂商 AVC MediaCodec` | 提供有效 SPS/PPS 和 IDR 图像；parser 在 IDR 处重发 SPS/PPS |
| H.264／AVC | `byte-stream`，`alignment=au` | `qgcandroidh264hwdec → h264parse → byte-stream/AU → 厂商 AVC MediaCodec` | 提供有效 SPS/PPS 和 IDR 图像；`h264parse` 在 IDR 处重发 SPS/PPS；分辨率、帧率、Profile／Level 位于遥控器 AVC decoder 支持范围内 |
| H.265／HEVC | `hvc1` | `qgcandroidh265hwdec → h265parse → byte-stream/AU → 厂商 HEVC MediaCodec` | 提供有效解码参数集和可开始解码的关键图像；实际格式由 parser 协商 |
| H.265／HEVC | `byte-stream`，`alignment=au` | `qgcandroidh265hwdec → h265parse → byte-stream/AU → 厂商 HEVC MediaCodec` | receiver 的原生 byte-stream 启动路径等待同一 AU 内按顺序出现 SPS、PPS、IRAP；VPS 按码流提供情况保留 |

**网络封装入口。** 新载荷的视频先经过网络解包，H.264 压缩数据进入 `qgcandroidh264hwdec`，H.265 压缩数据进入 `qgcandroidh265hwdec`，再由适配器完成 parser 转换和 MediaCodec 解码。使用 RTSP 的载荷可直接在视频设置页填写地址。其他入口由 `GstVideoReceiver::_makeSource()` 按 URI 协议创建，传输的数据必须与 URI 类型一致。

| 载荷输出／QGC 入口 | QGC 的处理方式 | 与硬解的关系 |
|---|---|---|
| `rtsp://`／`rtsps://`，RTP H.264 或 H.265 | 读取 SDP，由 `rtspsrc + parsebin` 选择解包器和 parser | 本项目 A8、Rouke 已验证的入口；RTSP 可协商 UDP 或 TCP interleaved RTP，编码处理相同 |
| `udp://`，RTP H.264 | `udpsrc` 使用 `application/x-rtp, encoding-name=H264, clock-rate=90000` | 解包为 H.264 后进入 AVC 硬解链路 |
| `udp265://`，RTP H.265 | `udpsrc` 使用 `application/x-rtp, encoding-name=H265, clock-rate=90000` | 解包为 H.265 后进入 HEVC 硬解链路 |
| `mpegts://`，UDP MPEG-TS | `udpsrc → tsdemux → parsebin` | 先从 TS 分离视频，再按视频编码进入对应硬解链路 |
| `tcp://`，TCP MPEG-TS | `tcpclientsrc → tsdemux → parsebin` | 接收 TCP 传输的 TS；RTSP 的 TCP interleaved 模式仍使用 RTSP 地址 |

**更换载荷时的兼容性判定。** 编码和封装决定 QGC 能否把视频整理成解码器输入，Profile、Level、位深、分辨率和帧率决定遥控器硬件能否处理该码流。更换载荷时核对以下项目：

| 核对项目 | 已验证或已实现的条件 | 新载荷的判定方式 |
|---|---|---|
| 编码与压缩格式 | H.264：`avc/avc3/byte-stream`，`alignment=au`；H.265：`hvc1`，或 `byte-stream` 且 `alignment=au`，均有适配代码 | 格式匹配时采用现有适配链路，再结合画面规格、参数集和设备能力判定；其他压缩组织方式先确认 parser 能否转换为表内格式；其他编码需配置对应硬解路径并验证 |
| 画面规格与编码档次 | 已验证 HEVC Main L4、8 bit、4:2:0、1080p25，以及 AVC High L3.1、720p30 | 相同规格可复用现有处理；Main10／10 bit、4:2:2／4:4:4、4K、更高帧率或 Level 需在目标遥控器验证厂商 decoder 能力 |
| 网络封装 | 已验证 RTSP／RTP／UDP；`udp://` RTP H.264、`udp265://` RTP H.265、`mpegts://` UDP TS、`tcp://` TCP TS 已有接收实现 | 按载荷实际输出选入口，确认服务端 SDP／RTP 类型和 QGC 解包结果一致 |
| 参数集和关键图像 | AVC 的 SPS/PPS＋IDR；HEVC 的解码参数集＋IRAP | 通过 SDP／codec_data 或带内码流提供有效参数集，并周期提供可开始解码的关键图像；parser 整理并重发参数集 |
| 遥控器设备 | 上述实测结果对应 Standard-10inch_A2／Android 13 | 更换遥控器时重新核对 `androidmedia` 提供的厂商 MediaCodec，确认支持新载荷的编码和画面规格 |
| 硬解播放确认 | 日志同时出现厂商 decoder 实例、`Decoder produced its first output frame`、sink 首帧 | 三项均成立，才能确认新载荷已通过硬解显示；RTSP 连接成功仅表示播放会话已经建立 |

**Android 显示链路。** 两路分别经过解包、压缩格式转换、厂商硬解和 Qt 显示；本地录像从各自的压缩流分支写入文件。两个自定义硬解适配器在 MediaCodec 后配置最多 2 帧的输出队列，显示短时变慢时丢弃旧帧，使画面跟上最新输入。现场硬解输出的外部纹理由 `glsinkbin` 适配为 `qml6glsink` 接收的二维 GL 纹理。

<a href="docs/assets/custom-development/diagrams/04-android-hardware-decode.svg"><img src="docs/assets/custom-development/diagrams/04-android-hardware-decode.svg" alt="A8 与 Rouke 的 Android 硬件解码路径" width="50%" /></a>

**实测来源。** `rouke-diagnostics-20261113-153903-xCnynk.tar.gz` 的 `device/logcat.txt`：两路压缩格式见第 1508、1730 行，MediaCodec 组件名见第 1553、1777 行，Rouke 解码／显示首帧见第 1803、1805 行，A8 解码／显示首帧见第 3858～3859、3862 行；设备型号和系统版本记录在 `device/device-start.txt`。

#### 3.2.4 首帧、错误分支与会话恢复

**管线进展标识。** 每次启动用 `receiver + URI + generation` 标识一代管线，各观察信号在对应代次内累积。

**从接收到显示的三个完成点。** 视频接收器依次确认“收到压缩数据”“解码器产出 raw 图像”“显示 sink 取得图像”。前一个阶段成功后，后一个阶段才有可处理的数据；程序分别记录这些时刻和当前管线代次，以判断应在哪一层恢复。例如网络错误触发重新建立播放会话，已收到压缩视频但解码失败时推进对应硬解路由，窗口图形资源失效则重新创建视频显示资源。`generation` 表示本次启动的代次，URI 变化或重新启动后使用新代次，首帧等待和恢复状态随之重新建立。

| 信号／状态 | 对应事实 | 使用位置 |
|---|---|---|
| `sourceFrameReceived` | 首个压缩媒体 buffer 已进入管线 | 区分源输入与解码阶段，启动首帧观察 |
| `videoDecoderSelected` | codec、插件和 decoder factory 已选定 | 硬解候选与格式恢复 |
| `decoderFrameReceived` | 解码器已输出 raw frame | 判定硬解输出是否成立 |
| `sinkFrameReceived` | 显示分支已取得帧 | 结束首帧等待、复位成功会话的失败计数 |
| `onVideoPipelineError` | 错误分支及该代次媒体进展 | 选择网络重连、硬解候选切换或图形资源重建 |

| 恢复参数／条件 | 数值与规则 | 处理方式 |
|---|---|---|
| GStreamer 首帧等待 | `max(rtspTimeout, 8 s) + 3 s`；20 s 配置对应 23 s | 已有 source 帧、尚无 sink 帧时观察；主路由 `AndroidVideoDecoderRecovery`，第二路由 `DualVideoManager` 执行 |
| 非 GStreamer 第二路解码启动等待 | `clamp(rtspTimeout × 1000, 10000, 30000)` ms | 接收已启动而解码未启动时使用 |
| 第二路失败重连 | `min(15000, 1000 × 2^min(failures,4))` ms | 阶梯为 1、2、4、8、15 s，成功解码／显示后复位失败计数 |
| H.265 硬解路由恢复 | 确认 H.265 后，按输入格式和候选顺序逐项推进 | `prepareHardwareRetry()` 管理下一代候选；候选状态按 URI 和格式记录 |
| RTSP 服务端在 OPTIONS 阶段关闭连接 | 同 URI 首次失败后使用基本请求头，再失败后跳过 OPTIONS 并进入 DESCRIBE | 跳过 OPTIONS 的阶段同时关闭 RTSP keepalive；状态按 URI 保存 |
| 只有 CAPS 的源超时 | 同 URI、同代次已确认 H.265，尚无 source／decoder／sink 帧 | `prepareCapsOnlyTimeoutRetry()` 允许一次封装格式重试 |
| A8 播放后停滞 | 已显示、前台、未录像，媒体停止至少 6 s | `A8RtspRecoveryPolicy::evaluate()` 请求重建会话 |
| A8 时钟跳变后的停滞 | 跳变发生于最近 10 s，RTP 与媒体停止至少 2 s | 使用较短的 2 s 恢复条件；RTCP NTP/RTP 相对到达时间差大于 30 s 被识别为跳变 |
| A8 恢复频率 | 每管线代次最多一次；同 URI 每 60 s 最多两次 | 使用单调时钟计算恢复预算 |

**图形资源恢复。** 第二路监听实际窗口的 `sceneGraphInvalidated/sceneGraphInitialized`。失效通知回到 GUI 线程后停止并释放 receiver/sink，以 `renderItemEnabled` 卸载旧 GL 显示项；窗口场景图恢复后创建新项及 receiver。窗口和初始化代次用于匹配回调。同窗口内普通 PIP 交换复用原视频对象，用户暂停状态跨恢复保留。

**A8 会话识别。** `A8RtspStreamRecovery` 按 URI host 与 A8 控制地址匹配会话，同时区分另一设备的控制地址；安装 RTP、解析后媒体及 RTCP 探针。该策略负责已经显示过画面的会话，启动首帧由 Video 1 的 `AndroidVideoDecoderRecovery` 和 Video 2 的 `DualVideoManager` 观察 source／decoder／sink 进展，等待上限为 `max(rtspTimeout,8 s)+3 s`。

#### 3.2.5 PIP 交换、缩放与相机栏联动

**主辅窗口布局。** `FlyView` 将地图、Video 1、Video 2 传入 `DualPipView.item1/item2/item3`。`_itemKey()` 使用 `map/video1/video2` 标识；`_initializeLayout()` 读取 `MainFlyWindowView`，`_reconcileLayout()` 根据当前可用内容恢复主窗及辅槽。点击辅窗时，`_activateSlot()` 将该项设为 `fullState`，原主画面进入被点击的辅槽，`_applyLayout()` 统一更新 `pipState`。

| 交互／事件 | 参数或判定 | 具体结果 |
|---|---|---|
| Video 1 成为主画面 | `mainViewKey == "video1"` | `syncCameraToMainView()` 选择 A8 控制栏 |
| Video 2 成为主画面 | `mainViewKey == "video2"` | 选择 Rouke 控制栏 |
| 地图／任务成为主画面 | `mainViewKey == "map"` | 保持当前相机选择 |
| 相机栏收起时交换 PIP | 仍监听 `mainViewKey` | 更新内部选择；再次展开前按当前主视频复核 |
| 手动选择相机 | `selectCamera()` | 切换前关闭原临时菜单和设置弹层；下一次主画面或模块启用状态改变时重新同步 |
| 某相机模块未启用 | 模块可用性判定 | 使用可用模块；在线状态另行决定控件可操作性 |
| PIP 默认尺寸 | 宽为父容器宽度的 20%，单窗高为宽的 `9/16` | 两个辅窗共享同一个 `_pipSize` |
| 拖动缩放 | 宽限制为父容器的 10%～75% | 指针映射至共同父坐标系，以按下时宽度及累计水平位移计算；仅改变显示几何 |
| 收起／展开 | `IsPIPVisible` 持久化 | 两个辅槽共用展开状态 |
| 桌面独立窗口 | `_showWindow()` 及窗口关闭回调 | 由 adapter 完成内容弹出与回收 |

相机选择信号链为 `DualPipView.mainViewKey → FlyView._cameraMainViewKey → FlyViewTopRightColumnLayout._mainViewKey`；初始化、主画面变化、模块启用状态变化和展开入口均调用同一同步函数。

#### 3.2.6 代码入口

| 功能 | 源码定位 | 关键实现 |
|---|---|---|
| 两路接线与 sink 归属 | [CustomPlugin.cc](custom/src/CustomPlugin.cc) | `createVideoSink()`、媒体绑定与解码策略安装 |
| 第二路生命周期 | [DualVideoManager.cc](custom/src/VideoManager/DualVideoManager.cc) | 配置合并、窗口初始化、代次、重连和图形资源恢复 |
| 源、parser 与录像分支 | [GstVideoReceiver.cc](src/VideoManager/VideoReceiver/GStreamer/GstVideoReceiver.cc) | URI 协议识别、RTSP 参数、压缩码流和显示分支 |
| Android 解码选择 | [AndroidVideoDecoderPolicy.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidVideoDecoderPolicy.cc) | factory 筛选、rank 和适配器注册 |
| 封装转换 | [AndroidH264HardwareDecoderAdapter.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidH264HardwareDecoderAdapter.cc)、[AndroidH265HardwareDecoderAdapter.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidH265HardwareDecoderAdapter.cc) | parser、CAPS filter、MediaCodec 和 2 帧队列 |
| H.265 恢复 | [AndroidH265DecoderFallback.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderFallback.cc)、[AndroidVideoDecoderRecovery.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidVideoDecoderRecovery.cc) | 逐 URI 路由、首帧和错误处理 |
| A8 播放停滞 | [A8RtspRecoveryPolicy.cc](custom/src/VideoManager/VideoReceiver/GStreamer/A8RtspRecoveryPolicy.cc)、[A8RtspStreamRecovery.cc](custom/src/VideoManager/VideoReceiver/GStreamer/A8RtspStreamRecovery.cc) | RTP/RTCP 观察、停滞时限与恢复预算 |
| PIP 与相机栏 | [DualPipView.qml](custom/src/FlightDisplay/DualPipView.qml)、[FlyViewTopRightColumnLayout.qml](custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml) | 主画面身份、交换、缩放及相机同步 |
| 两路地址 | [VideoCustom.SettingsGroup.json](custom/src/Settings/VideoCustom.SettingsGroup.json)、[VideoSettings.qml](custom/src/UI/AppSettings/VideoSettings.qml)、[FlyViewLinkSettings.qml](custom/src/FlightDisplay/FlyViewLinkSettings.qml) | 共享 Fact、编辑提交和持久化 |

---

<a id="a8"></a>

### 3.3 SIYI A8 Mini 相机控制

#### 3.3.1 功能入口、对象与数据链路

**A8 相机操作。** A8 固定关联 Video 1，一级控制栏提供倍率、拍照、单按钮录像启停及 SD 状态。设备控制由 SIYI UDP SDK 完成；本地照片、录像由同一路视频对象完成，保存流程见 [3.5 本地媒体](#media)。顶部 MAVLink 云台栏使用活动飞行器的云台对象，见 [3.6 云台姿态](#gimbal)。

**从相机连接到控件可操作。** A8 初始化时，Manager 会同时接入设备控制接口和 Video 1。设备控制接口负责回答“相机是否回应、当前正在录像吗、可用倍率上限是多少”；视频接收器负责提供“画面是否正在解码、当前视频分辨率是多少”。Manager 将这些结果汇总为界面属性，QML 控件再按属性显示连接状态、倍率和按钮可用性。例如相机已经回复状态，但视频尚未完成解码时，可以建立 SDK 在线状态；变倍还会继续等待当前视频会话及倍率能力就绪。按钮可用性由“控制回复 → Manager 属性 → 控件 enabled 条件”这条状态链确定。

**一次变倍如何完成。** 以卡录 1080P、当前有效上限为 5.5x、控制目标为 3.0x、步长为 1.0x 的短按放大为例，控件先把“放大一步”交给 Manager，倍率策略根据相机当前能力生成 4.0x 目标，再由 SDK 编码为绝对倍率请求。写出成功后界面立即显示本次目标，同时 Manager 开始主动查询实际倍率；相机运动中返回的中间值只更新实测状态，直到有效回读匹配 4.0x，才结束本次目标等待。这里的“目标”表示用户要求相机到达的位置，“实测”表示设备当时返回的位置。连续点击、长按和遥控器变倍都在这一区分下运行，界面显示与设备动作分别由明确的状态负责。

| 功能层 | 实现对象 | 输入、处理和输出 |
|---|---|---|
| 控件交互 | `GimbalCameraControl.qml`、`GimbalZoomControl.qml` | 接收触控按下/释放、显示目标倍率和录制状态；长按手势保存按下时的 Manager 和动作所有者 |
| 业务编排 | `GimbalControlManager` | 汇总 SDK 在线状态、卡录能力、视频尺寸、倍率目标、相机操作和本地媒体状态，向 QML 发布属性及变化信号 |
| 倍率规划 | `A8MiniZoomPolicy`、`ZoomStepPolicy` | 由步长、当前目标、卡录分辨率上限计算合法档位和长按显示目标；将目标与主动查询的实测倍率比较 |
| 协议收发 | `SiyiSdk`、`SiyiProtocol` | UDP 写出、数据报拆帧、长度/CRC/ACK 校验和有效业务响应分发 |
| 跨模块接线 | `CustomPlugin` | 创建设置与 Manager；将主路 receiver、视频项、协商尺寸和录像结果绑定到 A8 |

<a href="docs/assets/custom-development/diagrams/05-a8-camera-control.svg"><img src="docs/assets/custom-development/diagrams/05-a8-camera-control.svg" alt="A8 相机控制与设备状态回读" width="50%" /></a>

**面板展开与选择。** `FlyViewTopRightColumnLayout.qml` 用 `cameraControlDock` 横向排列面板和最右侧入口列；相机图标位于设置图标上方。`_cameraControlsExpanded` 初始为 false，每次应用启动重新初始化。展开时同步当前 PIP 主画面的相机选择，再加载 A8 或 Rouke 控制栏；任务视图保持当前选择。收起时关闭子菜单、结束连续变倍手势，Loader 保留本路 Manager 和页面草稿。录像、设备收包、遥控输入及校时由后台业务对象继续执行。两类设置弹层与相机面板使用互斥展开规则。

**统一视觉状态。** 控制栏采用双列布局、`#ccf5f7fa` 浅色背景和 `#152733` 深色图标/文字；按下使用浅青底色，已确认实际采集的录像按钮为红色，等待状态为琥珀色，离线动作灰显。SD 指示灯居中显示；ToolTip 展示 2 s，离开或隐藏控件立即关闭。面板高度按宿主可用区域裁剪并滚动，控件触控尺寸保持稳定。

#### 3.3.2 配置、在线判定与倍率能力

**持久配置。** 设置入口为“应用设置 → 飞行视图 → 云台相机 → SIYI A8 Mini”；下列键属于 `GimbalControl` 设置组，默认值用于尚未保存该键的配置。

| Fact 键 | 类型与默认值 | 可设置范围 | 运行作用 |
|---|---|---|---|
| `enabled` | bool，true | true / false | 启停 SDK 查询并控制相机栏可用状态 |
| `sdkHost` | string，`192.168.144.25` | 可解析的 IP 地址 | SIYI UDP 控制目标地址 |
| `sdkPort` | uint32，37260 | 1～65535 | SIYI UDP 控制目标端口 |
| `zoomStep` | double，1.0x | 0.1～4.5x，内部按 0.1x 量化 | 短按档距与长按目标档位的共同步长 |
| `uniRcZoomDirectionReversed` | bool，false | true / false | 反转 CH9 放大/缩小方向；触控按钮保持原方向 |
| `localMediaStorageEnabled` | bool，true | true / false | A8、Rouke 共用的本地媒体支路开关 |

**SDK 在线判定。** `_settingsChanged()` 配置端点并触发查询；`_pollSdk()` 以 2000 ms 周期查询卡录参数、最大倍率、相机状态，并按变倍事务状态补充当前倍率。成功发出相机状态查询后开启 1500 ms 响应等待；任一通过业务字段校验的 `packetReceived` 停止等待并设置 `sdkResponding=true`。等待期内始终无有效业务回复则置 false。该状态来自 SDK 通信；视频是否解码由独立属性维护。

**倍率解锁条件。** `zoomControlsUnlocked = enabled && videoStreamAvailable && maximumZoomKnown`；QML 同时检查 `sdkResponding`、方向端点及当前手势。能力由下表两种数据分别建立。

| 数据来源 | 接受条件 / 时效 | 对变倍的作用 |
|---|---|---|
| 当前拉流协商尺寸 | 1920×1080 或 1280×720；视频停止/会话改变后重新确认 | 标识当前 Video 1 会话可用于变倍操作 |
| `0x20`，streamType=0 | 有效卡录宽高；4500 ms 未刷新则失效 | 按卡录分辨率确定倍率上限 |
| `0x16` 最大倍率 | 有效范围 1.0～6.0x | 在卡录模式上限基础上进一步收紧范围 |
| receiver 尺寸回退 | 直接协商探针优先；VideoManager 尺寸持续稳定 1000 ms 后采用回退 | 为当前会话补齐有效视频尺寸 |

| 卡录分辨率（宽×高） | 模式上限 | 默认 1.0x 步长时的合法目标 |
|---|---|---|
| 3840×2160、4096×2160 | 1.0x | 1.0 |
| 2560×1440 | 3.5x | 1.0、2.0、3.0、3.5 |
| 1920×1080 | 5.5x | 1.0、2.0、3.0、4.0、5.0、5.5 |
| 1280×720 | 6.0x | 1.0、2.0、3.0、4.0、5.0、6.0 |

#### 3.3.3 SIYI 字节协议与业务反馈

**帧封装。** 当前发送格式为 `55 66 | CTRL=01 | LEN:uint16LE | SEQ=0000 | CMD:uint8 | DATA[LEN] | CRC16LE`，总长度为 `10+LEN`。CRC 覆盖头部至 DATA，初值 0、多项式 `0x1021`。普通接收 socket 匹配配置的来源 IP，再拆解数据报中的完整帧并校验长度、CRC 和 ACK 标志；业务 payload 合法后才发布状态信号。

| 功能 | CMD | 请求 DATA | 回复处理与业务结果 |
|---|---|---|---|
| 连续变倍 | `0x05` | int8：-1 缩小、0 停止、1 放大 | 回复中的倍率用于观测；目标到位由主动 `0x18` 查询确认 |
| 绝对倍率 | `0x0F` | 两字节：倍率整数部分、十分位；如 5.5x → `05 05` | 命令接受反馈进入后续倍率确认；A8 Manager 限定于当前能力范围 |
| 最大倍率 | `0x16` | 空 | 解析设备倍率上限，用于能力交叉确认 |
| 当前倍率 | `0x18` | 空 | 优先按整数/十分位编码解析；兼容小端 uint16/10 的有效返回值，如 `0A 00` → 1.0x |
| 卡录参数 | `0x20` | `00`，streamType=0 | 获取编码类型、宽高、码率 kbps、帧率；宽高进入倍率和本地照片尺寸策略 |
| 相机状态 | `0x0A` | 空 | 更新录像、SD、运动模式等状态 |
| 设备拍照 | `0x0C` | `00` | `0x0B` infoType=0 确认拍照成功；1 表示失败 |
| 设备录像切换 | `0x0C` | `02` | 通过随后 `0x0A` 的 `recordingStatus` 确认启停；`0x0B` infoType=4 表示录像失败 |
| 显式运动模式 | `0x0C` | `03`=Lock，`04`=Follow | 使用专用 `0x0A` 模式查询形成回读闭环，见 [3.6](#gimbal) |

**SD 与录像状态编码。** `recordingStatus` 同时影响设备录像和 SD 提示；SD 状态单独计时，有效期 5000 ms。

| `recordingStatus` | 录像解释 | SD 指示状态 |
|---|---|---|
| 0 | 已确认停止 | 插卡状态未确认，红点 |
| 1 | 已确认录制 | 已确认有卡，绿点 |
| 2 | 无存储卡，录像停止 | 已确认无卡，红点 |
| 3 | 视频数据丢失，录像状态不可用 | 插卡状态未确认，红点 |

#### 3.3.4 短按、长按与目标倍率确认

**短按步进。** 未达到 420 ms 的按压在释放时执行 `zoomIn()/zoomOut()` → `_sendZoomStep()` → `stepTarget()` → `sendAbsoluteZoom()`。合法档位从 1.0x 按 `zoomStep` 递增，同时包含精确能力上限。连续点击以上次提交目标作为规划参考；例如 1080P、步长 1.0x 时，5.0x 的下一档是 5.5x，5.5x 反向一步回到 5.0x。

**长按连续变倍。** 总按压时间达到 420 ms 后，`startZoomWithPressDuration()` 发送一次 `0x05` 连续运动；持续按压期间按 120 ms 调度查询并推进显示目标。合法目标的推进次数为 `max(1, floor(t/600 + 0.5))`，其中 t 是从按下开始的总毫秒数；推进沿合法档位列表执行，并限制在能力终点。放开后发送 `0x05=0`，进入停止回读阶段。

| 事件 / 阶段 | 数据与时限 | 状态更新 |
|---|---|---|
| 绝对目标提交 | 目标量化到 0.1x；完整操作截止 10000 ms | 本地写出后立即发布目标显示，设置绝对目标 pending |
| 目标到位 | 主动 `0x18` 查询；默认单次响应等待 1000 ms | `TargetTracker` 将实测量化为 0.1x，匹配误差≤0.051x 的一条有效目标样本完成确认 |
| 连续运动查询 | 调度周期 120 ms；单次查询等待 250 ms | 更新实测进展与按压目标；物理运动仍由该次 `0x05` 请求保持 |
| 连续运动释放 | 先发送停止，350 ms 后进行停止回读；收尾窗口 1000 ms | 保留本次显示目标和停止端点；管理回读与遗留停止副本 |
| 停止副本处理 | 80 ms 间隔、最多 2 次重试额度 | 新运动前处理该端点尚待发送的停止请求 |
| 连续运动最长时间 | 60000 ms | 结束本次运动并发送零速停止 |
| 隐藏/失焦/更换 Manager/能力失效 | `cancelZoomGesture()`、`cancelUniRcZoom()` | 按手势所有者结束运动；向手势启动时的 A8 对象提交停止 |

**目标值与实测值。** 一级栏显示由最近显式操作持有的控制目标；`0x18` 实测值参与初值建立、到位验证和停止回读。UniRC CH9 调用 `startUniRcZoom()/stopUniRcZoom()/cancelUniRcZoom()`，将 CH9 方向转换为 SIYI 连续变倍或绝对倍率请求，并通过主动倍率查询确认结果；完整的输入区间、启动条件与停止流程见 [3.3.6 遥控通道](#a8-rc-channels)。

#### 3.3.5 拍照、录像及控件反馈

**拍照事务。** `takePhoto()` 同时发起设备拍照和本地截图（本地开关开启时）。设备拍照等待窗口为 2000 ms；成功 `0x0B` 回执使设备照片计数增加并触发 UI 拍照反馈。本地照片独立更新本地计数和错误状态。

**录像意图协调。** 设备协议 `0x0C=02` 是切换动作，Manager 将用户点击转成明确的开始/停止意图。写出后延迟 400 ms 读取状态，在 2500 ms 命令窗口内等待目标状态匹配；状态响应匹配后完成本次设备操作。本地 receiver 与设备 SD 各自维护启停结果。

| UI / Manager 属性 | 精确定义 | 展示用途 |
|---|---|---|
| `recordingSessionActive` | 存在录制或待收尾会话 | 决定按钮的开始/停止方向 |
| `cameraRecordingPending`、`localRecordingPending` | 对应支路等待命令或 receiver 完成事件 | 显示等待状态及按钮可用性 |
| `recordingSessionCapturing` | `localActive || (cameraRecording && !cameraPending)` | 红色录制反馈与计时依据 |
| `sdCardStatusKnown && sdCardInserted` | 当前 SD 观察已确认且有卡 | SD 绿点条件 |
| `enabled && sdkResponding` | A8 功能开启且 SDK 有效响应 | 普通拍照、开始录像与变倍的 UI 连接条件 |

`videoRecordingAvailable` 在设备录像命令或本地启停仍为 pending 时返回 false；没有 pending 且已有录像会话时返回 true，提供停止操作。开始新会话时，满足“本地保存开启且 Video 1 正在 streaming”或“A8 功能开启且已取得相机状态”之一，即可返回 true。相机栏再结合 SDK 在线状态确定开始录像按钮是否可操作。

<a id="a8-rc-channels"></a>

#### 3.3.6 遥控通道：CH7／CH8 姿态、CH9 变倍与 CH10 回中／俯视

**通道输入与处理对象。** 系统将 CH7 定义为 A8 yaw（偏转）操作通道，将 CH8 定义为 pitch（俯仰）操作通道；CH9 用于镜头变倍，CH10 用于回中与向下俯视 90° 的交替动作。QGC 通过 UniRC SDK 的 `0x42` 消息获取 16 路通道值，请求推送频率为 `20 Hz`，每帧解析出 16 个有符号 16 位通道值。`UniRcChannelController::_handleChannelPacket()` 分别读取下标 `6、7、8、9`，交给 `UniRcChannelPolicy` 判定。下表的 `900～2100` 是 QGC 接受通道输入的区间，`1400/1600` 等数值是软件判定阈值，单位均为 SDK 原始通道值。

| 通道 | 系统功能 | QGC 判定区间 | 当前程序的处理与输出 |
|---|---|---|---|
| CH7 | yaw 偏转操作 | 有效值 `900≤v≤2100`；`1400≤v≤1600` 为中位区；`900≤v<1400` 或 `1600<v≤2100` 为手动姿态输入 | 调用 `noteManualAttitudeInput()`，将 CH10 的下一动作设为回中，并更新动作版本号 |
| CH8 | pitch 俯仰操作 | 有效值 `900≤v≤2100`；`1400≤v≤1600` 为中位区；`900≤v<1400` 或 `1600<v≤2100` 为手动姿态输入 | 调用 `noteManualAttitudeInput()`，将 CH10 的下一动作设为回中，并更新动作版本号 |
| CH9 | 镜头连续放大／缩小 | 有效值 `900≤v≤2100`；`1475≤v≤1525` 为中位区；`v<1475` 缩小，`v>1525` 放大 | 默认方向下生成 `-1/0/+1`，由 `GimbalControlManager` 执行 SIYI 变倍、停止和倍率回读 |
| CH10 | 回中／俯视 90° 交替 | 有效值 `900≤v≤2100`；`v≤1250` 松开；`v≥1750` 按下；`1250<v<1750` 保持原按钮状态 | 已先观察到松开、随后出现按下沿时，调用 `requestNextCh10Action()`，向活动 MAVLink 云台发送一次目标姿态请求 |

**CH7／CH8 的手动姿态检测与 CH10 状态更新。** 在 A8 的 QGC 通道处理模块中，CH7／CH8 用于识别用户正在手动调整姿态，让后续 CH10 从“回中”动作重新开始。例如 CH7 从 `1500` 变化到 `1700`，程序认为发生了手动偏转操作，把 `nextAction` 设置为 `Recenter`；CH8 从 `1500` 变化到 `1300` 时，程序认为发生了手动俯仰操作，调用 `noteManualAttitudeInput()`，将 `nextAction` 设置为 `Recenter`。这条 QGC 调用链输出的是 CH10 动作状态及其版本号。在这项检测中，`1400～1600` 是 SDK 原始通道值的中位区间；两侧有效输入表示用户正在调整姿态。CH10 再按共享的下一动作状态提交 `pitch` 和 `body yaw` 目标角度，单位为度。

CH9、CH10 均处于 `900～2100` 时，每个有效 SDK 帧都会检查 CH7、CH8。任一轴出现有效手动姿态输入，统一调用一次 `noteManualAttitudeInput()`，将下一动作设为 `Recenter`，并使 `revision` 加 1；两轴同时偏离中位时按该帧合并处理一次。下一动作已经是 `Recenter` 时，版本号仍递增；随后到达的命令结果使用其请求版本与当前版本进行匹配。

**CH9 的中位、方向与连续运动。** 启动或通道输入重建后，先收到一次 `1475～1525` 的中位值，CH9 才进入已解锁状态。之后向低值区拨动生成 `direction=-1`，向高值区拨动生成 `direction=+1`，回到中位生成 `0`。`GimbalControl/uniRcZoomDirectionReversed` 默认 false；设为 true 时将非零方向乘以 `-1`。修改该设置会停止当前 UniRC 变倍并重新等待 CH9 中位，同时使 CH10 重新等待松开，SDK 通道接收保持运行。

| CH9 事件 | 调用路径 | 协议与状态行为 |
|---|---|---|
| 首次离开中位 | `_applyZoomDirection()` → `startUniRcZoom(direction)` | 满足 SDK 在线、拉流会话及倍率能力条件，且首次规划目标尚未到倍率端点时，发送 SIYI `0x05`：`-1` 缩小、`+1` 放大；CH9 的非零输入只编码为这两个方向值 |
| 持续保持同一方向 | 每个有效 SDK 样本进入 `_applyZoomDirection()` | 已有本通道连续运动时保持当前动作并刷新运动定时器；Manager 按 `120 ms` 调度实际倍率查询和显示目标推进 |
| 当前只剩最后一个合法倍率区间 | `_startZoomWithPressDuration()` 判断首次目标已为倍率端点 | 用 `0x0F` 发送一次绝对倍率目标，保存本次已接受的方向，并等待 `0x18` 回读确认 |
| 回到中位 | `_applyZoomDirection()` 清除本次已接受的方向 | 已有 UniRC 连续变倍动作时调用 `stopUniRcZoom()`，向本次会话的 A8 地址发送 `0x05=0`，进入停止后的倍率回读 |
| 直接从低值区转到高值区，或从高值区转到低值区 | `_applyZoomDirection()` 先处理旧动作，再尝试启动新方向 | 已有连续动作时先发送停止，再执行新方向；变倍端点为设置的 SIYI UDP 地址，默认 `192.168.144.25:37260` |
| 启动条件暂未满足 | `_tryStartZoom()` 返回 false | 在该方向仍持续输入时，以至少 `250 ms` 的间隔重新尝试启动 |
| 通道停止更新或失效 | `cancelUniRcZoom()` 和通道策略复位 | 有效 `0x42` 帧持续 `350 ms` 未到达时结束输入；恢复后先经过中位重新解锁。CH9 或 CH10 超出 `900～2100` 时也复位本组 A8 输入 |

例如默认方向下，CH9 按 `1500 → 1700 → 1500` 变化，对应“中位解锁 → 连续放大 → 停止”；开启反向后，CH9 按 `1500 → 1700 → 1500` 变化对应“中位解锁 → 连续缩小 → 停止”。CH9 与 CH10 的动作状态分别维护，CH10 下一动作由姿态操作及其命令结果更新。触控和遥控共用 A8 Manager；遥控变倍开始时，Manager 先结束尚在持续的触控长按，再由 UniRC 持有这次连续变倍动作。

**CH10 的按下沿与角度动作。** CH10 使用边沿触发：例如先收到 `1200`，再收到 `1800`，产生一次按下事件；一直保持 `1800` 不会重复发送。再次操作需先回到 `≤1250`，再进入 `≥1750`。初始下一动作为回中，目标是 `pitch=0°、body yaw=0°`；回中最终命令成功后，下一动作改为俯视，目标是 `pitch=-90°、body yaw=0°`。这两项是一次性目标角度命令，与 CH7／CH8 的连续手动姿态输入不同。

| CH10 动作阶段或关联事件 | 状态变化与完成条件 |
|---|---|
| 有效按下沿 | 读取当前 `nextAction`（初始化为 `Recenter`）；协调器空闲时固定本次 Vehicle、云台及动作版本 `revision`，开始请求 |
| 申请控制权 | 通过 `COMMAND_LONG`（ID 76）发送 `MAV_CMD_DO_GIMBAL_MANAGER_CONFIGURE`（命令编号 1001）；等待该命令接受且 QGC 实际持有控制权 |
| 发送姿态 | 通过 `COMMAND_LONG`（ID 76）发送 `MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000）；回中使用 `0°/0°`，俯视使用 `-90°/0°`；角速度字段为 NaN，表示本次命令按目标角度执行 |
| 回中成功 ACK | 本次 `revision` 仍与当前状态一致时，下一动作切换为 `Pitch90` |
| 俯视成功 ACK | 本次 `revision` 仍有效时，下一动作切换回 `Recenter` |
| 命令拒绝或超时 | 本次事务结束，下一动作保留其当前值 |
| CH7 或 CH8 出现手动姿态输入 | 下一动作设为 `Recenter` 并递增 `revision`；较早命令的迟到 ACK 按其原版本处理 |
| 同一 SDK 帧既有 CH7／CH8 手动输入，又有 CH10 按下沿 | 先将下一动作设为回中，再读取下一动作；协调器空闲时开始本次回中请求 |
| 顶部工具栏动作 | Center 已发出后下一动作设为俯视；Tilt 90 或 Lock/Follow 操作已发出后下一动作设为回中 |

**CH10 的命令确认条件。** 协调器处于 `WaitingForFinalAck` 时，接纳匹配本次 Vehicle、manager component 和命令 `1000` 的结果回调。`ackResult=0`、`failureCode=0` 表示最终姿态命令被接受；请求保存的 `revision` 与当前版本一致时，才推进回中／俯视交替。界面的实际姿态角由云台遥测更新。

CH10 操作的实际目标为 `activeVehicle.gimbalController.activeGimbal`，由活动 MAVLink 云台身份决定；右侧相机栏当前选择 A8 或 Rouke 不改变这个目标。接管、回中预激活和最终 ACK 的完整时序见 [3.6 云台姿态、控制权与模式同步](#gimbal)。切换到 4G 后，16 路原始通道另由 `rawChannelsReceived → UniRcOverrideController` 进入 `RC_CHANNELS_OVERRIDE`（ID 70）通用转发链，其中也包括 CH7／CH8；该转发与这里的 A8 姿态检测、SIYI 变倍分别处理，链路条件见 [3.11 通信链路与 4G 遥控](#comms)。

<a href="docs/assets/custom-development/diagrams/06-a8-remote-channels.svg"><img src="docs/assets/custom-development/diagrams/06-a8-remote-channels.svg" alt="A8 遥控通道处理与云台姿态交替" width="50%" /></a>

| 开发定位 | 当前代码职责 |
|---|---|
| [UniRcChannelPolicy.h](custom/src/Android/UniRcChannelPolicy.h)、[UniRcChannelPolicy.cc](custom/src/Android/UniRcChannelPolicy.cc) | 接受区间、中位阈值、方向反转、CH10 松开解锁与按下沿 |
| [UniRcChannelController.cc](custom/src/Android/UniRcChannelController.cc) | SDK 通道分发、手动姿态状态更新顺序、CH9 开始／停止和 350 ms 输入失效处理 |
| [GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc) | UniRC 变倍动作所有者、SIYI 连续／绝对倍率命令、停止及倍率回读 |
| [Ch10GimbalActionState.h](custom/src/Gimbal/Ch10GimbalActionState.h)、[GimbalCenterCoordinator.cc](custom/src/Gimbal/GimbalCenterCoordinator.cc) | CH10 下一动作、revision、控制权接管、姿态请求与 ACK 交替 |
| [GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json) | `uniRcZoomDirectionReversed=false` 与共用变倍设置 |

#### 3.3.7 源码定位

| 功能定位 | 源码入口 |
|---|---|
| Fact 键、默认值和可调范围 | [GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json)、[GimbalControlSettings.cc](custom/src/Gimbal/GimbalControlSettings.cc) |
| 触控手势与一级栏 | [GimbalZoomControl.qml](custom/src/FlightDisplay/GimbalZoomControl.qml)、[GimbalCameraControl.qml](custom/src/FlightDisplay/GimbalCameraControl.qml)、[FlyViewTopRightColumnLayout.qml](custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml) |
| 在线、能力与动作编排 | [GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc)：`_pollSdk()`、`_sendZoomStep()`、`_startZoomWithPressDuration()`、`_handleCurrentZoom()` |
| 倍率计算与合法档位 | [A8MiniZoomPolicy.cc](custom/src/Gimbal/A8MiniZoomPolicy.cc)、[ZoomStepPolicy.cc](custom/src/Gimbal/ZoomStepPolicy.cc) |
| SIYI 帧及 UDP 收发 | [SiyiProtocol.cc](custom/src/Gimbal/SiyiProtocol.cc)、[SiyiSdk.cc](custom/src/Gimbal/SiyiSdk.cc) |
| 视频对象与业务对象绑定 | [CustomPlugin.cc](custom/src/CustomPlugin.cc)：`_ensureGimbalControlManager()`、`createVideoSink()` |

---

<a id="rouke"></a>

### 3.4 Rouke 载荷相机、MAVLink 53022 与设备校时

#### 3.4.1 模块职责与数据链路

**功能范围。** Rouke 绑定 Video 2，提供 LR1/OV2735 图像源切换、一次对焦、拍照、单按钮录像、云台回中、11 项相机/测距参数、TOF 实时测距、机载电脑/载荷设备校时和载荷程序退出。UniRC CH11、CH12、CH13 分别生成 yaw、pitch、roll 速度，CH14 触发角度回中。当前设置页的程序控制入口为“退出程序”；`program_restart` 保留为后端接口。

| 对象 | 状态所有权与职责 | 主要输入/输出 |
|---|---|---|
| `RoukeCameraControl` / `RoukeCameraSettings` | 一级动作栏、四个设置页、编辑草稿和显示状态 | 用户操作 → Manager；确认值/在线/录像状态 → 控件 |
| `RoukeControlManager` | QML API、Fact 配置、Video 2 绑定、本地照片/录像、SD 查询定时器 | 设置及 UI/SDK 输入 → Controller；视频首帧 → 有限参数读取 |
| `RoukePayloadController` | 独立 UDP socket、命令事务、参数缓存、设备在线、自动校时周期 | JSON 命令 ↔ MAVLink 53022 |
| `RoukeProtocol` | UTF-8 JSON 信封、内层帧、128 字节分片与接收字节流重组 | `QJsonObject` ↔ 连续内层帧字节 |
| `RoukeGimbalController` | 三轴输入解锁、速度映射、20 Hz 刷新及回中仲裁 | CH11～14 → `gimbal_speed_ctrl` / `gimbal_center` |

<a href="docs/assets/custom-development/diagrams/07-rouke-control-topology.svg"><img src="docs/assets/custom-development/diagrams/07-rouke-control-topology.svg" alt="Rouke 控制、独立校时与视频数据链" width="50%" /></a>

**控制端点与视频端点。** `RoukePayloadController` 使用自有 UDP socket，目标由 `roukeUdpHost/roukeUdpPort` 设置，默认 `192.168.144.110:8888`；本地端口由 `roukeLocalPort` 设置，默认 `0`，由操作系统分配。Video 2 读取 `secondaryRtspUrl`，默认 `rtsp://192.168.144.100:8554/live`，由 `DualVideoManager` 拉流。载荷在线状态 `sdkResponding` 由有效的 53022 内层通信确认，视频播放由独立接收器管理。

#### 3.4.2 连接设置、速度 Fact 与操作条件

**持久化配置。** 入口为“应用设置 → 飞行视图 → Rouke”；三轴速度在“Rouke 设置 → 控制 → 云台速度”提供第二个编辑入口，两处直接操作同一 `GimbalControlSettings` Fact。下表默认值以当前 JSON 元数据为准，已保存的合法设置继续生效。

| Fact / 属性 | 类型 | 默认值 | 接受范围与用途 |
|---|---|---|---|
| `roukeEnabled` | bool | true | 模块启停 |
| `roukeUdpHost` | string | `192.168.144.110` | 机载电脑 IPv4 地址 |
| `roukeUdpPort` | uint32 | 8888 | 1～65535；常规载荷命令及载荷在线时的机载电脑校时 |
| `roukeLocalPort` | uint32 | 0 | 0～65535；0 由系统分配本地接收端口 |
| `roukePayloadAddress` | int32 | 0 | 0～65535 对应 `payload_addr`；-1 禁止控制发送 |
| `roukeYawSpeedLimit` | int32 | 350（10 档） | 文本输入为 35～525 整数，元数据 `increment=35`；控制器按 35 的整档量化为 CH11 满行程上限 |
| `roukePitchSpeedLimit` | int32 | 105（3 档） | 文本输入为 35～525 整数，元数据 `increment=35`；控制器按 35 的整档量化为 CH12 满行程上限 |
| `roukeRollSpeedLimit` | int32 | 350（10 档） | 文本输入为 35～525 整数，元数据 `increment=35`；控制器按 35 的整档量化为 CH13 满行程上限 |
| `roukeYawReversed` | bool | false | true 时反转 CH11 yaw 速度正负方向 |
| `roukePitchReversed` | bool | false | true 时反转 CH12 pitch 速度正负方向 |
| `VideoCustom.secondaryRtspUrl` | string | `rtsp://192.168.144.100:8554/live` | Video 2 地址，由两处视频设置入口共享 |

**速度归一化。** `RoukeGimbalSpeed::normalizeLimit()` 将已保存上限按 35 的整数倍对齐，最大限制为 525；低于 35 时使用代码回退常量 yaw=350、pitch=175、roll=350。pitch 的 JSON 默认 105 与非法配置回退 175 分别承担“首次设置”和“非法值修正”两种语义。详细通道区间、方向和公式见 [3.4.11 三轴速度归一化、离散档位与方向](#rouke-speed-mapping)。

| 条件 / 状态 | 判定方式 | 使用范围 |
|---|---|---|
| `available()` | 功能启用、IPv4/远端端口有效、socket 已绑定、地址码为 0～65535 | UDP 发送能力、参数读取、SD 查询、云台速度入口 |
| `sdkResponding` | 收到本地址码合法 `source=psdk,target=msdk` 内层帧后保持 10 s | 一级设备动作亮起、参数应用门控 |
| 相机 `pending` | 一项相机动作或参数请求正在等待 ACK | 相机命令串行化、应用按钮等待状态 |
| `gimbalCenterPending` | 独立回中请求等待 ACK | 回中按钮及非零速度仲裁 |
| 手动机载电脑校时 `routeReady` | 初次载荷检测已完成，或已收到有效载荷通信 | 允许点击机载电脑校时按钮；使用已经选好的端口 |
| 离线设置浏览 | 设置页已创建且功能入口可见 | 可切页、编辑草稿和本地速度 Fact；设备应用按对应在线条件执行 |

`setConfiguration()` 在端点变化时结束旧会话、重绑 socket，并清理运行参数与命令队列。地址码、远端 IP、远端端口共同确定载荷目标；机载电脑回复返回 QGC 实际绑定的本地端口。

#### 3.4.3 一级控制栏与四页设置布局

**动作布局。** 一级栏采用三行双列：图像源/回中、对焦/设置、拍照/录像；对焦位于拍照正上方。底部显示居中 SD 指示及 TOF/手动拍照组合入口。普通状态使用图标，录像进行中变红；相机面板的展开、PIP 主画面同步选择由飞行视图统一管理。

| 设置页 | 分组与控件 | 数据源和交互 |
|---|---|---|
| 相机参数 | 曝光与色彩、对焦与镜头、图像输出 | 8 项相机参数；逐项草稿、读取、应用、确认徽标 |
| 测距拍照 | TOF 实时距离、拍照模式、触发开关、触发距离阈值 | 只读距离及 3 项参数；阈值单位 cm，实时距离单位 m |
| 设备校时 | 本机时间、机载电脑、载荷设备 | 两个目标独立状态与“校时”按钮 |
| 控制 | yaw/pitch/roll 最大速度、载荷设备程序控制 | 速度写本地 Fact；退出程序发 `program_exit` |

**面板几何与响应式排版。** `RoukeCameraSettings` 首选宽度为 `defaultFontPixelWidth×48`、高度为 `defaultFontPixelHeight×24`。一级栏可视区域作为 `settingsAnchorItem`，面板在其左侧弹出并顶部对齐；`cameraSettingsBounds` 提供仪表/罗盘之外的可用区域，映射到 Overlay 后约束尺寸。左侧竖向导航、顶部标题及底部状态固定，每页使用独立 `Flickable` 纵向滚动；窄窗口改为纯图标导航和可换行参数行。

| 公共样式/尺寸 | 实现规则 |
|---|---|
| 颜色与材质 | 浅色背景、深色文字/图标、细边框、小圆角；二级主体及三级菜单背景不透明度 80% |
| 参数框宽度 | `TextMetrics`/`FontMetrics` 测量最长选项、整数、单位和箭头，形成共享 `settingsEditorWidth` |
| 控件高度 | `max(defaultFontPixelHeight×1.65, 移动端 minTouchPixels×0.75)` |
| 应用按钮 | 统一 `settingsActionWidth=defaultFontPixelWidth×8`，固定靠行右侧；输入框紧邻其左侧 |
| 列间距 | `settingsColumnGap=defaultFontPixelWidth×0.5`；读取按钮放在下方状态行 |
| 参数字体 | 资源字体 `QGC Camera Sans`，数值/参数名/操作采用分层字重；说明与单位使用应用字体 |
| 菜单与滚动 | 下拉菜单限于内容区；父页滚动时关闭菜单，保留编辑草稿 |
| 应用状态灯 | 待应用/等待/失败为灰，成功应用并完成必要回读后为绿；继续编辑或离线清除成功灯 |

**草稿和确认值。** `RoukeCameraParameter` 将 `dirty` 草稿与 `cameraParameters` 的设备确认值分别保存。已确认选项按协议索引选中相应名称，确认徽标保留“索引 · 名称”；未确认且未编辑时输入框留空。手动读取、离线和关闭重开保持未提交草稿；下拉选项在语言变化后通过 `optionDraftValue` 恢复选择。

#### 3.4.4 相机/测距参数字段与取值

**参数定义源。** `RoukePayloadController.cc::kCameraParameters` 定义 11 项参数的键名、命令、字段、操作码和接受范围。表中字段均位于 JSON `data`。`INT_MAX=2147483647` 表示当前 C++/QML 整数表示范围；快门、光圈和焦距原始值的设备有效索引表尚未定义。

| 参数键 / 页面 | SET 命令与字段 | 设置值域及索引含义 | GET 请求 / 回读值 |
|---|---|---|---|
| `iso` / 相机 | `lr1_iso`：`action=1,value=n` | `n=0…34`，ISO 设置编码 | 同命令 `action=0,value=0`；回读实际 ISO 整数 0…INT_MAX，如 1600 |
| `whiteBalance` / 相机 | `lr1_white_balance`：`action=1,value=n` | `n=0…14`，白平衡索引 | 同命令 `action=0,value=0`；回读索引 |
| `focusMode` / 相机 | `lr1_focus_mode`：`mode=n` | 0 AF-S；1 AF-A；2 AF-C；3 DMF；4 MF | 当前接口仅 SET；成功后补读 `focusValue` |
| `shutterSpeed` / 相机 | `lr1_shutter_speed`：`shutter_speed=n` | 代码接受整数 0…INT_MAX；设备快门索引表待提供 | 当前接口仅 SET |
| `focusValue` / 相机 | `lr1_focus_value_set`：`value=n` | 代码接受整数 0…INT_MAX；对焦位置原始值 | `lr1_focus_value_get`，`data={}`；回读 `value` |
| `aperture` / 相机 | `lr1_aperture`：`aperture_index=n` | 代码接受整数 0…INT_MAX；设备光圈索引表待提供 | 当前接口仅 SET |
| `imageQuality` / 相机 | `lr1_image_quality`：`quality=n` | 1 Light；2 Standard；3 Fine；4 Extra fine | 当前接口仅 SET |
| `imageSize` / 相机 | `lr1_image_size`：`operate=1,size=n` | 0 L/大；1 M/中；2 S/小；3 VGA | 同命令 `operate=0,size=0`；回读 `size` |
| `photoMode` / 测距 | `lr1_photo_mode`：`mode=n` | 0 手动拍照；1 TOF 触发拍照 | 当前接口仅 SET |
| `triggerPhoto` / 测距 | `lr1_trigger_photo`：`enable=n` | 0 关闭；1 开启 | 当前接口仅 SET；初始未确认时留空 |
| `distanceThreshold` / 测距 | `lr1_distance_threshold`：`distance_cm=n` | 整数 30…15000，单位 cm | 当前接口仅 SET |

**ISO 的读写表示。** GET 返回实际 ISO，SET 使用 0～34 编码。当前程序把实际值显示在确认区域，ISO 输入框保留独立编码草稿（`syncReportedValueToDraft=false`）；代码没有内置实际 ISO 到设置编码的换算表。普通首次 GET 更新设备确认值；已有 SET 提交目标的合法 GET 将核对状态设为 `reported`，表示实际值已读回，设置编码与实际 ISO 的对应关系由设备定义。

**数值展示。** 相机页行下仅显示已有定义的索引范围；对焦模式、成像质量、图片大小和拍照模式等下拉框显示名称，底层 `value` 保留整数索引。`focusValue` 为原始对焦值，当前镜头控制栏不以该值表示毫米焦距或变倍倍率。

#### 3.4.5 有限读取、写后回读与确认缓存

**三个读取事件。** 当前端点会话分别消费三个初始化事件，各事件仅排入尚未确认的可读参数，顺序为 `iso → whiteBalance → focusValue → imageSize`。同项排队请求合并，相机命令通道空闲后逐项发送。

| 事件 / 阶段位 | 调用入口 | 读取条件 |
|---|---|---|
| 有效配置启动 / `1` | Manager → `initializeCameraParameters()` | 初次配置可用时建立初始化队列 |
| Video 2 首次出帧 / `2` | `notifyVideoFrameReceived()` | 初始化已启用且该会话尚未消费首帧阶段 |
| 载荷通信就绪 / `4` | `_handleFrame()` → `_initializeParameterStage(4)` | 接纳本地址码有效载荷内层帧 |
| 用户逐项读取 | `requestCameraParameter(key)` | 发送对应 GET；有效端点即可发起 |
| 用户批量读取 | `refreshCameraParameters()` | 将四个可读项排队；关闭页可取消尚未发送的手动批次 |
| 可读参数 SET 成功 | `_applyParameterAck()` | 排队该参数一次强制 GET，用于写后核对 |

**从设备读取页面初值。** 用户打开相机设置页时，页面显示的是当前端点会话中已经收到并确认的参数。实际读取由控制器管理：连接配置可用、第二路视频首次出帧、载荷首次有效回应，分别提供一次读取机会。例如 QGC 启动时载荷还未上电，第一轮请求可能没有结果；之后视频显示，或者载荷开始回应，程序会利用对应的新事件补读尚未确认的项目。

每轮按 ISO、白平衡、焦距值、图片大小的顺序逐项发送；如果 ISO 已经读到，下一轮直接跳过它。三个事件都消费后，页面保留最近确认值，后续读取由用户点击刷新或参数应用后的核对流程发起。这样，打开、关闭设置页只改变界面展示，不会重新启动一轮持续查询。

**单项事务。** 相机通道同一时刻只等待一项命令。待发送参数队列、当前命令及已确认缓存分别保存；已确认项跳过初始化补读，读取失败后通过后续未消费事件或用户刷新再次请求。

<a href="docs/assets/custom-development/diagrams/08-rouke-parameter-confirmation.svg"><img src="docs/assets/custom-development/diagrams/08-rouke-parameter-confirmation.svg" alt="载荷参数应用、写后回读与确认状态" width="50%" /></a>

**以图片大小的修改为例。** 用户选中“中”并点击“应用”后，QML 把选项转换为索引 `1`，控制器发送 `lr1_image_size`，其中 `operate=1,size=1`。收到设置成功 ACK 后，程序继续发送 `operate=0,size=0` 读取相机当前值；这里读取请求中的 `size=0` 是协议请求字段，页面最终显示以回执为准。返回 `size=1` 时，本次修改完成核对；返回 `size=0` 时，页面显示相机实际报告的“大”，并记录提交值与回读值不同。

用户正在编辑的草稿和设备确认值分别保存，应用或读取过程中不会把两者混为一个值。

ISO 采用另一种读写表示：设置输入是 `0～34` 的编码，读取结果可能是 `1600` 这样的实际 ISO；当前程序分别展示两者，合法回读进入 `reported` 状态，索引与实际感光度的对应关系仍以厂商索引表为依据。

| 事件 | 缓存、草稿与 UI 状态 |
|---|---|
| GET 返回合法值 | 更新 `cameraParameters`；若有写后核对目标，则更新 `cameraParameterVerification` |
| 可读项 SET 成功 | 保留最近设备报告值，转入 `verifying`；等待一次 GET |
| 仅设置项 SET 成功 | 有效字段确认设备值；协议允许的空成功 `data` 确认本次提交值 |
| SET 明确拒绝 | 保留先前确认值与用户草稿，显示设备错误 |
| SET 超时或只发送了部分分片 | 对应值撤销确认，写后状态为未完成；一次对焦/对焦模式操作同时撤销旧 `focusValue` |
| GET 失败 | 保留最近确认值；写后核对标记 `unverified` |
| 10 s 载荷通信失鲜 | 保留会话内参数，标记为上次确认；应用按离线状态禁用 |
| 端点会话更换/进程重启 | 清空参数及核对缓存，重新建立三个有限读取阶段 |

**刷新按钮。** 已确认且在线、没有等待或核对失败的参数隐藏读取按钮；未确认、离线或核对失败时显示，等待期间禁用。按钮位于状态行，隐藏时输入框与应用列的位置保持一致。参数确认缓存属于当前进程的端点会话，持久化配置由 Settings Fact 单独负责。

#### 3.4.6 TOF 拍照组合与实时测距

**拍照模式组合。** 一级栏的 `setPhotoCaptureMode(tofEnabled)` 是两步串行事务；设置页两个单项控件则各自提交一个字段。两种入口共享同一确认缓存。

| 目标模式 | 第一步 | 第一步成功 ACK 后 | UI 选中条件 |
|---|---|---|---|
| TOF 拍照 | `lr1_photo_mode`，`mode=1` | `lr1_trigger_photo`，`enable=1` | 在线、无相关等待且两个确认值为 `(1,1)` |
| 手动拍照 | `lr1_photo_mode`，`mode=0` | `lr1_trigger_photo`，`enable=0` | 在线、无相关等待且两个确认值为 `(0,0)` |
| 未确认/混合值 | 不自动修改设备值 | 保持各参数实际确认值 | 两个组合入口均不选中 |

`photoCaptureModePending` 覆盖两次 ACK，期间相机写入和自动读取等待组合事务完成。任一步拒绝、回执值不符、超时或端点重置即结束剩余步骤。

**拍照按钮条件。** 按钮调用 `RoukeControlManager::takePhoto()`，载荷请求为 `lr1_take_photo`。按钮要求 Rouke 功能启用、`sdkResponding=true`，并满足以下任一条件：控制 socket 可用、相机命令及拍照模式组合事务均空闲；或者 `localMediaStorageEnabled=true`。TOF／手动模式值不参与按钮禁用判定。本地照片的完成状态由视频抓图结果更新。

**TOF 推送。** 实时距离栏使用 M400 3.1.31，由机载电脑转发至 QGC：

| 信封/字段 | 接受值 | 处理 |
|---|---|---|
| `cmd/source/target/type/code` | `push_ranging_result / psdk / msdk / req / 0` | 内层帧通过路由与地址码校验后处理 |
| `data.distance` | JSON 数值，非负整数，0…INT_MAX | 按米解释，写入 `tofDistanceMeters`；0 显示 `0 m` |
| 有效期 | 10 s | 每次合法推送续期，数值或有效性变化时发 `tofDistanceChanged` |
| 无数据/超时/禁用/换端点 | `tofDistanceKnown=false` | 显示框为空；单位 m 固定靠右，数值靠左 |

距离推送同时刷新载荷在线状态，但保持独立的通知和有效期；不会作为相机命令 ACK 完成等待中的操作。设置页只显示最新推送值，页面切换不额外查询距离。

#### 3.4.7 MAVLink 53022 分层编码与接收

**内层信封与帧。** `encodeRequest()` 生成紧凑 UTF-8 JSON，默认目标为 `psdk`，校时/发现调用可指定 `osdk`。

```json
{"source":"msdk","target":"psdk","type":"req","cmd":"lr1_iso","msg":"","code":0,"data":{"action":0,"value":0}}
```

```text
F0 E0 | JSON长度 LE16 | UTF-8 JSON | 00 | F1 E1
 2 B        2 B           N B      1 B   2 B
```

长度字段只计 JSON 字节，最大 65535；内层帧总长度为 `N+7`。`00` 为当前协议的校验占位字节。解码逐项检查头尾、长度、UTF-8 完整性和 JSON 信封。

**外层消息布局。** `VK_PAYLOAD_DATA_RELAY`（ID 53022）使用 MAVLink 2，`CRC_EXTRA=37`，定义 payload 长度为 132 字节。发送 SYSID=255、COMPID=190，使用私有 MAVLink 序号/编解码状态。

| payload 偏移 | 字段 | 类型/长度 | 发送内容与接收规则 |
|---|---|---|---|
| 0～1 | `payload_addr` | uint16 LE | 当前 Fact 地址码；内层业务须匹配配置地址 |
| 2 | `reserve` | uint8 | 发送 0；接收记录该字段，不以其数值筛除消息 |
| 3 | `data_len` | uint8 | 本条有效字节数 1～128 |
| 4～131 | `data` | uint8[128] | 内层连续字节片段，发送时剩余数组补零 |

`splitFrame()` 以最多 128 字节顺序切分完整内层帧，每片编码为一条完整 MAVLink 2 消息、一个 UDP 数据报。各片直接延续内层字节流，无额外分片头；同一命令全部分片在一次调用内连续写出。MAVLink 2 采用标准尾零裁剪，实际线上 payload 长度可短于 132，标准解码恢复尾部零值。

**接收处理顺序。** `_readDatagrams()` → `_handleMessage()` → `StreamDecoder::append()` → `_handleFrame()` → 对应业务 ACK 处理器。

| 处理层 | 具体匹配条件 / 数据结构 |
|---|---|
| UDP 来源 | 来源 IP 等于配置地址；端口为配置控制端口或 14603 |
| MAVLink 外层 | 数据报内完整解析，CRC/格式有效；业务消息为 MAVLink 2 的 53022 |
| 14603 身份 | 只接纳 SYSID=1、COMPID=192 的 53022 |
| 分片重组 | 按 `sourcePort + payload_addr + sysid + compid` 分流，最多 8 条；未完成帧 3.5 s 无后续分片时清理 |
| 载荷内层路由 | `source=psdk,target=msdk`，信封及地址码有效；更新载荷在线 |
| 机载电脑内层路由 | `source=osdk,target=msdk`；接纳 `get_version/time_sync` ACK 和 `heartbeat` 请求；独立于载荷在线状态 |
| ACK 关联 | 匹配命令名、业务等待通道及内层帧开始时保存的本地请求版本；校时同时匹配本次发送端口 |

本地请求版本用于把分片重组结果关联到等待事务，不写入厂商 JSON 信封。`gcs.custom.gimbal.rouke.trace/raw` 提供外层/内层统计及原始帧观察，详细采集入口见第 4 章。

#### 3.4.8 相机动作、录像意图与 SD 状态

**命令与并行事务。** 相机参数、图像源、对焦、拍照、录像和程序操作共用串行相机通道。回中、SD 查询及两个目标校时各自维护等待定时器；速度刷新独立发送。

| 功能 / 方法 | 命令与 `data` | 成功确认及状态 |
|---|---|---|
| 图像源 / `setView()` | `lr1_switch_view`，`view_type=4` LR1、`5` OV2735 | ACK 更新 `viewType/viewKnown` |
| 一次对焦 / `autoFocus()` | `lr1_focus`，`{}` | 成功后撤销旧对焦值并排队一次 `focusValue` GET |
| 拍照 / `takePhoto()` | `lr1_take_photo`，`{}` | 成功 ACK 增加设备照片计数；Manager 同时管理 Video 2 本地照片 |
| 录像 / `setRecording()` | `lr1_record`，`action=0` 开始、`1` 停止 | ACK 更新 `recording/recordingKnown`；本地录像有独立接收器状态 |
| 三轴速度 / `sendGimbalSpeed()` | `gimbal_speed_ctrl`，`yaw_speed/pitch_speed/roll_speed` | 0 停轴，±35～±525；拒绝应答触发输入取消 |
| 角度回中 / `centerGimbal()` | `gimbal_center`，`{}` | 匹配成功 ACK 后 `gimbalCenterStatus=success`，显示“回中指令已确认” |
| SD 查询 / `requestSdCardStatus()` | `get_sdcard_capacity`，`{}` | 校验 `total_capacity/free_capacity` 后更新卡状态 |
| 退出程序 / `exitPayloadProgram()` | `program_exit`，`{}`，目标 psdk | 当前请求成功 ACK 后显示“退出指令已确认” |
| 重启程序 / 后端接口 | `program_restart`，`{}`，目标 psdk | 与退出共用相机事务；设置页无此按钮 |

**超时常量。** 相机命令、回中、SD 单次查询和每个校时请求均等待 3500 ms；载荷响应有效期为 10000 ms。响应过期后 `sdkResponding=false`，视角/录像已知标记清除，参数保留为上次确认值。

**单按钮录像意图。** `recordingStopRequired` 决定下一次点击的方向，开始请求已提交或本地开始录制后保存停止意图。开始等待期间再次点击会排队停止；停止已等待时保持同一停止请求。停止意图按 `远端IP:端口/payload_addr` 保存在内存，同目标重连继续使用。远端确认或本地实际采集成立时 `recordingSessionCapturing=true`，驱动红色图标及计时；Video 2 文件收尾流程见 [3.5](#media)。

**SD 卡确认。** 有效配置建立后立即查询一次，之后每 10 s 查询。成功 `code=0` 的回复中，总量与剩余量须为合法整数，`total_capacity>0` 且 `0≤free_capacity≤total_capacity`，据此设置 `sdCardStatusKnown/sdCardInserted`。确认有效期 25 s；未知、超时、非法容量或零总量显示未确认状态。

**退出程序状态。** 提交后清除尚未发送的参数读取队列，标记三个初始化阶段已完成，并暂停载荷自动校时；新的手动读取仍可由用户触发。状态沿 `idle → pending → success/failed/timeout/uncertain` 更新，成功显示绿色确认文字。载荷心跳连续静默至少 10 s 后重新出现，建立新通信周期并解除自动校时暂停。

**回中结果。** CH14 和 UI 使用同一个回中接口。当前请求成功 ACK 清除历史不确定标记；同请求的迟到成功 ACK 可更新确认显示，动作结束信号只发一次。此处“已确认”表示协议应答，云台最终姿态取设备遥测。

#### 3.4.9 设备校时的路由、心跳周期与独立事务

**时间字段。** `time_sync` 使用 QGC 本机 `QDateTime::currentDateTime()`，分别提取 `year/month/day/hour/minute/second` 六个整数；年接受 1～9999。UI 记录本次提交的本地时间和时区字符串，线上字段为本地年月日时分秒。

| 目标 | 请求 `target` | 发送路由 | 接受的成功回执 |
|---|---|---|---|
| 载荷设备 | `psdk` | `roukeUdpHost:roukeUdpPort`，默认 `192.168.144.110:8888` | `source=psdk,target=msdk,type=ack,cmd=time_sync,code=0` |
| 机载电脑，载荷在线 | `osdk` | `roukeUdpHost:roukeUdpPort`，默认 `192.168.144.110:8888` | `source=osdk,target=msdk,type=ack,cmd=time_sync,code=0` |
| 机载电脑，载荷离线 | `osdk` | `roukeUdpHost:14603`，默认 `192.168.144.110:14603` | `source=osdk,target=msdk,type=ack,cmd=time_sync,code=0`；外层 SYSID=1、COMPID=192，来源端口 14603 |

**手动路由选择。** 初次有效配置启动 10 s 载荷检测；收到有效 psdk 帧即将机载电脑端口设为控制端口，10 s 内无载荷回应则设为 14603。之后随载荷响应/超时事件更新缓存路由。手动按钮只使用已确定端口，提交后该次事务固定使用所选端口匹配 ACK。两个目标各自拥有 `status/time/message/serial/remotePort/timer`，其中一个等待不占用另一个目标或相机参数通道。

**点击“校时”时发生的操作。** 机载电脑按钮使用控制器已经维护好的目标端口：有效载荷响应使路由指向控制端口，载荷检测或通信超时后则指向同一 IP 的 `14603`。因此载荷未安装时，完成在线判定后点击机载电脑“校时”，即可向独立服务发送 `target=osdk` 的 `time_sync`；载荷设备按钮始终向控制端口发送 `target=psdk`。

每次点击都取 QGC 此刻的本地年月日时分秒，并为对应设备建立独立等待状态。该次请求使用的端口会固定到结果确认结束，即使其间另一设备上线改变后续路由，也仍按原请求端口匹配当前回执。

自动校时已经提交过，也不影响用户再次手动校时；其中一个设备等待回执时，另一设备和相机参数操作仍有自己的事务状态。绿色指示表示本次收到了匹配的成功 ACK。

**独立在线发现。** `enableStartupTimeSync()` 启用发现后，配置有效时立即执行一次 `_probeStartupTimeSyncPeers()`，随后每 5 s 发送两条 `get_version`：

| 发现请求 | 接收源及心跳条件 | 用途 |
|---|---|---|
| `target=osdk` → `roukeUdpHost:14603`，默认 `192.168.144.110:14603` | 14603 返回 53022，SYSID=1、COMPID=192；内层 `source=osdk,target=msdk,type=req,cmd=heartbeat,code=0` | 向独立服务登记 QGC 回复端口，并以持续 OSDK 心跳建立机载电脑通信周期 |
| `target=psdk` → `roukeUdpHost:roukeUdpPort`，默认 `192.168.144.110:8888` | 内层 `source=psdk,target=msdk,type=req,cmd=heartbeat,code=0`，地址码匹配 | 登记路由返回端点，并建立载荷通信周期 |

`get_version` ACK 用于版本/通信响应，普通飞控 MAVLink 回流用于传输诊断；自动校时周期由上述独立心跳驱动。每个设备心跳有效期为 10 s，状态定时器每 1 s 检查；合法心跳持续更新 `lastSeen`。

<a href="docs/assets/custom-development/diagrams/09-device-time-sync.svg"><img src="docs/assets/custom-development/diagrams/09-device-time-sync.svg" alt="机载电脑与载荷设备自动校时" width="50%" /></a>

**以 QGC 先启动、无人机后上电为例。** QGC 持续向机载电脑的 `14603` 端口和载荷控制端口发送发现请求，机载电脑独立服务收到请求后向 QGC 的实际 UDP 来源端口持续发送 OSDK 心跳。首个有效 OSDK 心跳启动 10 s 载荷观察窗口：窗口内收到 PSDK 心跳，就分别通过控制端口为机载电脑和载荷设备校时；窗口结束时仍无 PSDK 心跳，就先通过 `14603` 为机载电脑校时。若载荷稍后上线，程序再补发该载荷本周期的校时，机载电脑已经提交的自动任务保持完成提交状态。

两个设备各自记录心跳和本周期是否提交，因此持续心跳只维持在线状态，不会周期发送校时。某设备心跳静默达到 10 s 后再次出现，会被识别为新的通信周期，再次获得一次自动提交机会；这一判定也覆盖 QGC 持续运行期间无人机断电后重新上电的情况。

**自动提交规则。** 代码以每台设备的通信周期 `cycle/submitted` 去重；机载电脑独立心跳在线是启动自动任务的共同条件。QGC 提前打开时持续发现，设备之后上电即可进入相同流程。

| 工况 | 自动行为 |
|---|---|
| OSDK 新上线，10 s 内接到 PSDK 心跳 | OSDK 经控制端口提交一次；PSDK 经控制端口提交一次 |
| OSDK 新上线，观察窗口结束仍无 PSDK | OSDK 经 14603 提交一次；载荷保持未提交 |
| OSDK 本周期已提交，PSDK 后续上线 | 仅补交 PSDK 一次；手动 OSDK 路由随载荷在线更新为控制端口 |
| 两个设备持续心跳 | 保持本周期 submitted，不周期发送 time_sync；get_version 发现继续 |
| 对应设备心跳静默 10 s 后再次出现 | 对应 `cycle` 递增，重新允许一次自动提交 |
| 自动校时失败或超时 | 本周期提交标志保留；用户可通过该目标手动按钮重新提交 |
| 用户手动校时 | 独立新事务，不修改自动任务的本周期提交规则 |

**结果确认。** 每次提交按目标独立进入 `pending`；3500 ms 内匹配来源、目标、命令、本地 serial 和请求端口的成功 ACK 后进入 `success`，灯变绿。拒绝为 `failed`、超时为 `timeout`，重新手动提交建立新确认尝试。`submitted` 表示本通信周期已发起过自动任务，与设备是否成功执行的状态分别保存。

<a id="rouke-rc-channels"></a>

#### 3.4.10 CH11～CH14 遥控通道与三轴云台操作

**通道分工与数据入口。** CH11 控制 yaw 偏转速度，CH12 控制 pitch 俯仰速度，CH13 控制 roll 横滚速度，CH14 发起云台角度回中。`UniRcChannelController::_handleChannelPacket()` 从已解析的 16 路 SDK 通道数组中取出下标 `10、11、12、13`，调用 `RoukeControlManager::updateUniRcGimbalChannels()`。Manager 将原始值交给 `RoukeGimbalController::updateChannels()`，控制器完成中位解锁、方向判断和速度档位换算，再由 `RoukePayloadController` 编码并发送命令。

三轴的标称杆量都是 `1050～1950`，回位值为 `1500`。程序接受 `[900,2100]` 内的通道值，并将小于 1050、大于 1950 的有效输入分别限制到两个满行程端点。三轴需要先同时进入 `[1400,1600]` 中位区，随后离开中位的输入才产生速度命令。

| 通道／数组下标 | 控制功能 | 输入区间和方向 | 初始条件与实际输出 |
|---|---|---|---|
| CH11／10 | yaw 偏转速度 | `[1400,1600]` 输出 0；未开启反向时，`[900,1399]` 输出负速度，`[1601,2100]` 输出正速度 | CH11、CH12、CH13 同时进入中位后解锁；`roukeYawSpeedLimit` 默认 350，即最大 10 档；`roukeYawReversed=true` 交换正负方向；输出 JSON 字段 `yaw_speed` |
| CH12／11 | pitch 俯仰速度 | `[1400,1600]` 输出 0；未开启反向时，`[900,1399]` 输出负速度，`[1601,2100]` 输出正速度 | CH11、CH12、CH13 同时进入中位后解锁；`roukePitchSpeedLimit` 的 JSON 默认值为 105，即最大 3 档；`roukePitchReversed=true` 交换正负方向；输出 JSON 字段 `pitch_speed` |
| CH13／12 | roll 横滚速度 | `[1400,1600]` 输出 0；`[900,1399]` 输出正速度，`[1601,2100]` 输出负速度 | CH11、CH12、CH13 同时进入中位后解锁；`roukeRollSpeedLimit` 默认 350，即最大 10 档；代码固定反向；输出 JSON 字段 `roll_speed`；拨轮回位使横滚速度归零 |
| CH14／13 | Rouke 云台角度回中 | `[900,1250]` 为释放；`[1251,1749]` 保持按钮状态；`[1750,2100]` 为按下 | 首次先接到释放值，再响应一次按下沿；结束三轴速度输出后发送一次 `gimbal_center`；持续按住保留按钮已按下状态，回中事务在收到 ACK 或等待达到 3500 ms 时结束；再次触发需先释放再按下 |

**连续速度与回中动作。** 推动 CH11、CH12、CH13 时，QGC 将杆量换算为带正负方向的整数速度档位，把三轴结果合并为一条 `gimbal_speed_ctrl`，按 50 ms 周期刷新。杆量回到中位后，对应字段为 0，表示停止该轴转动。CH14 调用的是 `gimbal_center`，属于一次性位置动作：控制器先结束速度输出，再提交回中，等待指令回执。回中事务结束后，三轴重新经过中位，才能开始下一轮速度操作。

**速度设置的两个入口。** “应用设置 → 飞行视图 → Rouke 载荷”和“Rouke 相机栏 → 设置 → 控制”共用 `roukeYawSpeedLimit`、`roukePitchSpeedLimit`、`roukeRollSpeedLimit` 三个 Fact。应用设置入口在结束编辑时提交数值；Rouke 设置页在点击“应用”或按回车时提交。数值写入 Fact 后，两个入口同步显示保存值，`RoukeControlManager::_gimbalSettingsChanged()` 更新三轴控制器。

两个入口的速度输入框均接受 `35～525` 的整数，Fact 元数据 `increment=35` 对应一档 35，控制器使用 `value/35*35` 计算有效速度上限。例如输入 40，Fact 保存值为 40，当前有效上限为 35，即第 1 档；下次创建设置对象时，持久化上限也归一化为 35。将 pitch 上限设为 350 时，CH12 满杆输出 `+350` 或 `-350`，中间行程按最大 10 档重新划分。

**命令封装与发送目标。** 速度请求使用 `source=msdk`、`target=psdk`、`type=req`、`cmd=gimbal_speed_ctrl`，`data` 中同时包含 `yaw_speed`、`pitch_speed`、`roll_speed`。回中请求使用 `cmd=gimbal_center`，`data` 为空对象。JSON 经 `RoukeProtocol` 封装和分片后装入 MAVLink 2 的 `VK_PAYLOAD_DATA_RELAY`（ID 53022），发送目标取自 `roukeUdpHost/roukeUdpPort`，默认 `192.168.144.110:8888`，载荷地址 `roukePayloadAddress` 默认为 0。

<a href="docs/assets/custom-development/diagrams/10-rouke-gimbal-channels.svg"><img src="docs/assets/custom-development/diagrams/10-rouke-gimbal-channels.svg" alt="Rouke 三轴速度与回中控制链路" width="50%" /></a>

<a id="rouke-speed-mapping"></a>

#### 3.4.11 三轴速度归一化、离散档位与方向

**协议量与物理量。** `gimbal_speed_ctrl` 的三个字段为带符号整数：`0` 停止该轴；非零幅值 `35～525`，每 `35` 对应一档，共 15 档。设备以整数除法 `value/35` 解释速度档位。QGC 的设置值和报文字段采用速度档位编码；界面以“协议值／35”显示对应档位。

| 轴 / Fact | 新配置的 JSON 默认值 | 异常上限的回退常量 | 可调域 | 正方向计算 |
|---|---|---|---|---|
| yaw / `roukeYawSpeedLimit` | 350，10 档 | `DefaultYaw=350` | 输入整数 35～525；控制上限量化为 35 的整数倍 | CH11 高于 1600 为正、低于 1400 为负；`roukeYawReversed=true` 后交换正负方向 |
| pitch / `roukePitchSpeedLimit` | **105，3 档** | **`DefaultPitch=175`，5 档** | 输入整数 35～525；控制上限量化为 35 的整数倍 | CH12 高于 1600 为正、低于 1400 为负；`roukePitchReversed=true` 后交换正负方向 |
| roll / `roukeRollSpeedLimit` | 350，10 档 | `DefaultRoll=350` | 输入整数 35～525；控制上限量化为 35 的整数倍 | CH13 固定反向：低于 1400 为正、高于 1600 为负 |

已有有效 Fact 值继续使用。`normalizeLimit()` 对低于 35 的配置使用本轴回退常量，对高于 525 的配置限制为 525，其余经 `value/35*35` 向零取整到完整档位。因此“JSON 默认值”和“非法配置回退值”在 pitch 轴分别为 105 与 175。

**行程映射公式。** 令 `v` 为有效通道输入，`L` 为归一化后的最大协议值，`N=L/35` 为最大档位，`r` 为方向系数（yaw/pitch 按反向 Fact 取 ±1，roll 固定为 -1）：

```text
若 1400 ≤ v ≤ 1600：speed = 0
否则：
    offset = clamp(v, 1050, 1950) - 1500
    level  = max(1, qRound((abs(offset) - 100) × N / 350.0))
    speed  = sign(offset) × level × 35 × r
```

`qRound` 对此处非负数执行最近整数取整，半档向上取整。中位死区宽度为 200，单侧有效行程为 `450-100=350`；死区外最小输出为 1 档。

**从杆量到速度报文的例子。** 开始控制前，CH11、CH12、CH13 需要同时进入 `[1400,1600]` 中位区间，控制器据此建立本轮操纵状态。将 yaw、pitch、roll 上限分别设为 `350、105、350`，并将 `roukeYawReversed`、`roukePitchReversed` 设为 `false`。将 CH11 从 `1500` 推到 `1775`，会得到 yaw 第 5 档，即 `yaw_speed=175`；此时 CH12、CH13 均为 `1500`，报文中的 `pitch_speed` 和 `roll_speed` 均为 `0`。

将 CH12 从 `1500` 推到 `1775` 时，CH12 因当前默认上限为 `105`、共 3 档，取整后输出 `pitch_speed=70`；将 CH13 从 `1500` 推到 `1775` 时，其默认上限为 `350` 且固定反向，输出 `roll_speed=-175`。三轴分别按自身的最大档位和方向配置计算最终协议值。

控制器每 50 ms 把三个轴的最新值合为一条 `gimbal_speed_ctrl`；某一轴回到中位，只把这一轴置零，其余轴继续按当前杆量转动。CH14 或界面“回中”才发起位置回中动作。

**默认 10 档的完整输入区间（CH11、CH13）。** 表中低端/高端均为闭区间；yaw 方向按未反向配置，roll 方向与 yaw 相反。

| 档位 / 幅值 | 低端通道区间 | 高端通道区间 | yaw 低端 / 高端 | roll 低端 / 高端 |
|---|---|---|---|---|
| 1 / 35 | 1348～1399 | 1601～1652 | -35 / +35 | +35 / -35 |
| 2 / 70 | 1313～1347 | 1653～1687 | -70 / +70 | +70 / -70 |
| 3 / 105 | 1278～1312 | 1688～1722 | -105 / +105 | +105 / -105 |
| 4 / 140 | 1243～1277 | 1723～1757 | -140 / +140 | +140 / -140 |
| 5 / 175 | 1208～1242 | 1758～1792 | -175 / +175 | +175 / -175 |
| 6 / 210 | 1173～1207 | 1793～1827 | -210 / +210 | +210 / -210 |
| 7 / 245 | 1138～1172 | 1828～1862 | -245 / +245 | +245 / -245 |
| 8 / 280 | 1103～1137 | 1863～1897 | -280 / +280 | +280 / -280 |
| 9 / 315 | 1068～1102 | 1898～1932 | -315 / +315 | +315 / -315 |
| 10 / 350 | 900～1067 | 1933～2100 | -350 / +350 | +350 / -350 |
| 停转 / 0 | 1400～1600 | 1400～1600 | 0 | 0 |

**当前默认 3 档的完整输入区间（CH12）。** pitch 未启用反向时如下；修改最大速度 Fact 后按同一公式重新分配档位区间。

| 档位 / 幅值 | 低端通道区间及输出 | 高端通道区间及输出 |
|---|---|---|
| 1 / 35 | 1226～1399 → -35 | 1601～1774 → +35 |
| 2 / 70 | 1109～1225 → -70 | 1775～1891 → +70 |
| 3 / 105 | 900～1108 → -105 | 1892～2100 → +105 |
| 停转 / 0 | 1400～1600 → 0 | 1400～1600 → 0 |

<a id="rouke-gimbal-transactions"></a>

#### 3.4.12 三轴刷新、停轴及回中事务

**三轴合成输出。** `RoukeGimbalController` 保存三个轴的最新速度，每 50 ms（20 Hz）调用一次 `sendGimbalSpeed(yaw,pitch,roll)`。一轴归中时其字段变为 0，其余非零轴继续发送。发送入口再次校验 0 或 ±35～±525 的整数，范围内的非整档值经有符号整数除法量化。

| 触发事件 | 状态变化 | 实际发送行为 |
|---|---|---|
| 初次连接/取消后，三轴同时位于 `[1400,1600]` | `_axesArmed=true` | 仅解锁；后续偏离中位才开始速度输出 |
| 任一轴死区外且已解锁 | 保存最新三轴目标 | 首次立即发送，之后每 50 ms 刷新 |
| 单轴回到中位 | 该轴速度=0 | 同一三轴报文中的其他轴继续保持各自目标 |
| 三轴归中，且此前发送过运动 | 清除运动状态 | 立即全零，随后以 50 ms 间隔最多补发 2 份全零，共最多 3 份 |
| 任一速度通道越界、350 ms 失鲜、后台、传输/配置变化 | `cancel()`；三轴及按钮重新等待解锁 | 结束周期非零输出，并执行全零停控流程 |
| CH14 按下沿或 UI 回中 | 三轴解锁状态清除；回中事务优先 | 此前有速度输出时先发送全零；取消延迟零速副本，再发送一次 `gimbal_center` |
| 回中等待期间 | `gimbalCenterPending=true` | 暂停非零速度输出 |
| 回中成功或失败结束 | 重新等待三个轴同时中位 | 接到新的中位样本后方可再次速度控制 |

CH13 的自动回中拨轮回到 1500 只对应 `roll_speed=0`；云台角度回中由 CH14 或 UI 回中操作发起。CH14 使用独立按钮状态机，与 CH10 的回中/俯视交替状态分别管理。

#### 3.4.13 源码入口

| 文件 | 具体实现入口 |
|---|---|
| [GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json)、[GimbalControlSettings.cc](custom/src/Gimbal/GimbalControlSettings.cc) | 端点、地址码、速度默认值/范围、反向与上限归一化 |
| [RoukeCameraControl.qml](custom/src/FlightDisplay/RoukeCameraControl.qml) | 一级动作栏、图像源、单按钮录像及 TOF/手动组合选择 |
| [RoukeCameraSettings.qml](custom/src/FlightDisplay/RoukeCameraSettings.qml)、[RoukeCameraParameter.qml](custom/src/FlightDisplay/RoukeCameraParameter.qml) | 四页导航、共享列宽、草稿/确认值、读写及校时/退出控件 |
| [RoukeControlManager.cc](custom/src/Gimbal/RoukeControlManager.cc) | Fact 监听、QML 方法、有限参数读取触发、SD 轮询、Video 2 媒体绑定 |
| [RoukePayloadController.cc](custom/src/Gimbal/RoukePayloadController.cc) | `kCameraParameters`、`_writeCommand()`、`_readDatagrams()`、`_applyParameterAck()`、`_scheduleStartupTimeSync()` 和各事务状态 |
| [RoukeProtocol.cc](custom/src/Gimbal/RoukeProtocol.cc) | `encodeRequest()`、`splitFrame()`、`StreamDecoder` |
| [RoukeGimbalController.cc](custom/src/Gimbal/RoukeGimbalController.cc)、[RoukeGimbalSpeed.h](custom/src/Gimbal/RoukeGimbalSpeed.h) | 三轴速度、固定 roll 反向、中位解锁、停止与回中 |
| [RoukeRawMavlinkTrace.h](custom/src/Gimbal/RoukeRawMavlinkTrace.h) | 原始 53022 样本、分段 HEX 与接收统计 |
| [CustomPlugin.cc](custom/src/CustomPlugin.cc)、[DualVideoManager.cc](custom/src/VideoManager/DualVideoManager.cc) | 对象组装、Video 2 接收器和首帧/媒体回调 |
| [CustomOverrides.cmake](custom/cmake/CustomOverrides.cmake)、[MAVLink/CMakeLists.txt](custom/src/MAVLink/CMakeLists.txt) | 团队生成头文件提交选择与编译接口；53022 的 ID/CRC/布局由 Controller 编译期断言核对 |

---

<a id="media"></a>

### 3.5 双路本地照片、录像与 Android 图库

#### 3.5.1 媒体来源与保存拓扑

**双路媒体绑定。** `GimbalControlManager` 固定绑定 Video 1，`RoukeControlManager` 固定绑定 Video 2。各路分别持有视频显示项、receiver、照片请求序号、录像文件名和会话状态。PIP 主辅位置切换只改变显示布局，媒体捕获仍使用原路对象。

**从拍照按钮到本地图片。** 用户在 A8 或 Rouke 相机栏拍照时，所属 Manager 一边调用设备协议，一边在本地保存开关开启时请求抓取本路视频图像。抓图对象在插件初始化时已经与相机绑定，因此即使把 A8 放到辅窗，再手动选中 A8 控制栏拍照，取到的仍然是 Video 1。捕获采用异步回调：渲染线程准备好画面后，把图像交给照片工作线程进行尺寸整理和 JPEG 编码，最后提交文件并更新本地照片计数。异步的含义是界面提交任务后继续响应操作，文件结果由稍后的完成事件返回；设备 SD 拍照和本地图片也各自报告结果。

**从录像停止到图库可见。** 本地录像直接从对应 receiver 的压缩码流分支生成文件，receiver 可以理解为负责接收、解析和输出该路视频的对象。开始时 Manager 保存目标文件名，并等待这个文件的启动结果；停止时，接收器还要结束录像分支、完成容器封装并关闭文件。封装完成意味着 MP4、MOV 或 MKV 文件的结构已经收尾，此后 Android 发布队列才将成品复制到公共图库并更新媒体索引。因此“录制已停止”和“图库已经出现新文件”是连续的两个完成阶段，前者由视频接收器通知，后者由 Android 媒体发布流程确认。

| 操作支路 | A8 | Rouke | 文件来源及完成依据 |
|---|---|---|---|
| 设备 SD 拍照 | SIYI `0x0C=0` | `lr1_take_photo` | 设备侧生成图像，以设备协议回应更新操作状态 |
| QGC 本地照片 | 主路视频项 `grabToImage()` | 第二路视频项 `grabToImage()` | RTSP 解码画面；JPEG 原子写入成功后更新本地状态 |
| 设备 SD 录像 | SIYI `0x0C=2` 与状态回读 | `lr1_record` | 设备自身录制；通过相应设备协议更新状态 |
| QGC 本地录像 | 主路 receiver 压缩码流 | 第二路 receiver 压缩码流 | 接收器录像分支重封装文件；封装结束后发布图库 |

**本地开关。** “应用设置 → 视频 → 本地视频存储”的 `GimbalControl/localMediaStorageEnabled` 默认 true，两路相机共用。开启时，拍照/录像动作同时尝试设备 SD 与本地支路；关闭时保留设备操作并结束本地录像意图。两条支路独立报告成功、pending 和错误。

<a href="docs/assets/custom-development/diagrams/11-local-media-pipeline.svg"><img src="docs/assets/custom-development/diagrams/11-local-media-pipeline.svg" alt="相机文件生成与本地图库发布" width="50%" /></a>

**文件类型分工。** 本地录像采用接收到的编码码流与所选容器进行重封装；本地照片采用解码图像生成 JPEG。载荷 SD 原件复制属于设备文件传输接口，当前本地媒体链路的输入是视频流；现有 M400 的图片/日志列表与 `mop_get_file` 成功回执未定义可供此模块使用的原始视频下载接口。

#### 3.5.2 设置键、默认格式与保存目录

**视频设置共用。** 两路 Manager 直接读取原生 `VideoSettings` 的容器与容量 Fact；文件格式索引与 `VideoReceiver::FILE_FORMAT` 对应。

| 设置键 | 类型 | Desktop 默认 | Mobile 默认 | 范围 / 实现语义 |
|---|---|---|---|---|
| `GimbalControl/localMediaStorageEnabled` | bool | true | true | 两路本地媒体共同启停 |
| `Video/recordingFormat` | uint32 枚举 | 0 | 0 | 0=MKV，1=MOV，2=MP4；实际扩展名为 `.mkv/.mov/.mp4` |
| `Video/enableStorageLimit` | bool | false | true | 开启历史本地录像容量清理 |
| `Video/maxVideoSize` | uint32，MB | 10240 | 2048 | 最小 100；计算字节数时乘以 `1024×1024` |

| 平台 / 文件阶段 | 目录与命名 | 代码落点 |
|---|---|---|
| Desktop 照片 | `AppSettings::savePath()/Photo` | Manager 创建并检查可写目录 |
| Desktop 录像 | `AppSettings::savePath()/Video` | Manager 向 receiver 提供完整输出路径 |
| Android 暂存 | 所选卷应用外部目录下 `Custom-QGroundControl/Staging/Photo` 或 `Video` | `AndroidMediaLibrary::mediaStagingDirectory()` |
| Android 公共照片 | `Pictures/Custom-QGroundControl/` | Java 发布目标与 MediaStore 条目 |
| Android 公共录像 | `Movies/Custom-QGroundControl/` | Java 发布目标与 MediaStore 条目 |
| A8 文件名 | `yyyy-MM-dd_hh.mm.ss.zzz_local_NNN.ext` | 本机时间，精确到毫秒；照片 `.jpg`，录像扩展名由 `recordingFormat` 决定；照片请求编号与录像分段编号分别递增，不足三位补零 |
| Rouke 文件名 | `Rouke_yyyy-MM-dd_hh.mm.ss.zzz_local_NNN.ext` | 使用 QGC 本机时间，精确到毫秒；照片为 `.jpg`，录像按 `recordingFormat` 选择 `.mkv/.mov/.mp4`；本路照片请求序号与录像分段序号分别递增，不足三位补零；A8 与 Rouke 独立计数 |

#### 3.5.3 本地照片：像素尺寸、异步捕获与原子写入

**照片处理流程。** `takePhoto()` → `_captureLocalVideoFrame()` → `QQuickItem::grabToImage()` → 单线程照片池 → `QImageWriter` → `QSaveFile::commit()`。截图目标为本路视频项，输出内容是该视频画面。

| 阶段 | 输入条件与算法 | 输出 / 通知 |
|---|---|---|
| 捕获准备 | 本路正在解码，视频项及窗口有效，保存目录可写；每路限制一个仍占用渲染资源的抓图任务 | 创建请求序号、文件名及尺寸快照 |
| 源尺寸解析 | `resolveSourcePixelSize()` 依次采用协商尺寸、隐式像素尺寸、渲染像素尺寸；Manager 提供 receiver 与显示项信息 | `sourcePixelSize`，物理像素 |
| 输出尺寸选择 | A8 优先使用有效卡录尺寸，随后使用视频尺寸；Rouke 按当前视频源尺寸并检查像素限制 | `outputPixelSize` |
| 抓图几何 | 源尺寸按目标框 `KeepAspectRatio` 缩放，得到 `contentPixelSize`；逻辑抓图尺寸为 `round(contentPixelSize / DPR)`，每维至少 1 | `grabLogicalSize`，Qt 逻辑像素 |
| 异步捕获 | `grabToImage()` 的 `ready` 回调提交图像；等待上限 5000 ms | 对应请求的图像快照 |
| 图像整理 | `prepareImageForSaving()` 校正 DPR 舍入、等比缩放，并在目标尺寸内居中补黑边 | 统一物理输出尺寸的 `QImage` |
| JPEG 编码 | `QImageWriter`，quality=100；`QSaveFile` 原子提交 | 成功后增加本地照片计数，再进入平台发布 |

**像素范围。** Rouke 源尺寸和输出尺寸均要求长边≤4096、短边≤2160、像素总量≤8,847,360（4096×2160）。A8 的卡录目标尺寸决定保存尺寸，图像细节来自当前拉流。PIP 显示尺寸不直接用作已协商视频的保存尺寸。

**任务生命周期。** 每路照片线程池最大线程数为 1。抓图结果由与窗口关联的 lifetime 对象持有；超时或换视频项后，通过请求序号区分任务回调。已经提交给 worker 的图像继续按文件/尺寸快照写入，退出时等待照片 worker 完成。

#### 3.5.4 本地录像：所有权、分段与状态机

**录制启动。** 各 Manager 调用所属 `VideoReceiver::startRecording(outputFile, format)`；`GstVideoReceiver` 创建录像分支中的 parser、mux 和 filesink。对采用原生 H.265 byte-stream 路径且协商为 H.265 的输入，录像分支增加 `h265parse`，`config-interval=-1`，由 mux 协商所需的 hvc1/hev1 格式；视频显示分支保持原来的输入配置。

| 状态数据 | 定义 | 状态推进事件 |
|---|---|---|
| `intent` | 用户希望本地录像继续，且本地开关允许 | 开始/停止操作、开关变化、断流策略 |
| `startPending` | 已提交指定文件的启动请求 | 与请求文件名匹配的启动完成事件 |
| `owned/ownershipConfirmed` | 本 Manager 的启动已成功，拥有该 receiver 录像的停止权 | 成功启动或补偿停止流程 |
| `active` | 本地支路实际参与当前会话 | receiver 录制状态与启动结果共同协调 |
| `stopPending` | 已提交停止，等待关闭录像分支 | 真实停止/录制结束事件 |
| issued file bases | 已提交分段的文件身份集合 | 对应启动结果、迟到结果和完成结果被关联后移除 |

<a href="docs/assets/custom-development/diagrams/12-recording-lifecycle.svg"><img src="docs/assets/custom-development/diagrams/12-recording-lifecycle.svg" alt="本地录像生命周期与成品发布" width="50%" /></a>

**A8 会话协调。** `GimbalMediaSessionPolicy::localAction()` 根据意图、开关、pending、实际录制和 ownership 选择 `StartOwned/StopOwned/ConfirmOwned`；已由原生入口启动的录像以 `AdoptExternal/ReleaseExternal` 观察，停止权仍属于启动方。取消发生在启动成功回调之前时，保留文件身份，匹配的迟到成功随后进入补偿停止。

**Rouke 成品完成。** `onStopRecordingComplete(STATUS_OK)` 表示停止请求被接收器接受；同一 receiver 发出 `recordingChanged(false)` 后，`_finishLocalRecording()` 将已关闭文件交给图库发布。receiver 更换时解除旧对象回调，原对象释放后由 `finalizeDetachedLocalMedia()` 处理其暂存成品。

| 时序或事件 | A8 / Video 1 | Rouke / Video 2 |
|---|---|---|
| 启动等待 | 3000 ms | 3000 ms |
| 每轮停止等待 | 5000 ms；超时最多补发一次停止，后续结束 pending 并报告状态 | 5000 ms；仍持有 receiver 时续发停止并等待真实结束通知 |
| 视频断流 | 关闭当前分段，保留有效用户意图；新流恢复且前段收尾后新建文件 | 清除本地录制意图并结束当前文件；恢复后由新的用户录制操作启动 |
| 流正常而录像异常结束 | 等待用户动作或新视频会话再启动 | 按本路 receiver 回调结束当前录像状态 |
| 显式停止 / 开关关闭 | 清除本地意图并收尾本段 | 清除本地意图并收尾本段 |
| 应用退出 | 各路录像收尾最多等待 3000 ms，再等待照片 worker；公共媒体队列等待上限 120000 ms | 关闭本地录制意图；录像收尾最多等待 3000 ms，再等待本路照片 worker；Android 公共媒体发布队列最多等待 120000 ms |

**录制计时。** 计时使用 `recordingSessionCapturing`，即至少一条支路已经确认实际采集。设备 SD 的确认、receiver 启动成功、文件封装完成和图库可见分别由不同事件表示。

#### 3.5.5 Android 公共图库发布与恢复

**JNI 发布链路。** `AndroidMediaLibrary` 调用 `QGCCustomMediaLibrary`。Java 以单线程 `PUBLICATION_EXECUTOR` 串行处理发布和容量清理，发布请求按源路径去重。

| 阶段 | API 29+（Android 10+） | 较低 API |
|---|---|---|
| 创建目标 | MediaStore 创建/恢复条目，填写 MIME_TYPE、RELATIVE_PATH，设置 `IS_PENDING=1` | 创建公共 Pictures/Movies 目标文件 |
| 复制成品 | 从已关闭的 Staging 文件复制，核对内容并完成提交 | 复制到公共目录 |
| 公开可见 | 清除 `IS_PENDING`，完成公共媒体条目 | `scanFileAndWait()` 等待 MediaScanner 索引 |
| 完成登记 | 登记已发布 URI、源清理阶段和本安装媒体记录 | 登记已发布公共文件与清理阶段 |
| 暂存源处理 | 公共成品完成后清理源；未完成的源留给后续发布 | 公共文件复制并完成 MediaScanner 索引、发布登记后，删除暂存源及旧索引；源清理阶段由 journal 记录并在后续恢复 |

**重启恢复。** `existingMediaSourceDirectories()` 遍历已挂载卷，检查 `getExternalFilesDirs(null)` 下的 `Custom-QGroundControl/Staging/Photo`、`Staging/Video`，以及 `getExternalMediaDirs()` 下的 `Custom-QGroundControl/Photo`、`Video`。启动恢复还检查 `AppSettings::photoSavePath()` 和 `videoSavePath()`，将符合本地媒体命名规则、尚待发布的文件交给发布队列。

`recoverStalePendingPublicationsOnce()` 恢复未完成任务。发布 journal 分别记录 pending URI、已发布 URI 和待清理源文件，使“成品公开”和“删除暂存源”两个阶段可以独立续作。

#### 3.5.6 容量清理规则与源码入口

**容量计算。** `cleanupOldLocalVideos()` 在 **A8 新录像分段启动前** 调用；阈值为 `maxVideoSize × 1024 × 1024` 字节。Desktop 统计保存目录内 MKV/MOV/MP4 总量，在总量≥阈值时按时间从旧到新删除匹配 `_local_至少3位数字.扩展名` 的可写录像。Android 在同一发布队列中清理本次安装登记且可访问的公共录像。照片不计入该录像配额，暂存源由发布完成流程清理。

| 功能定位 | 源码入口 |
|---|---|
| 开关及原生视频设置 | [VideoSettings.qml](custom/src/UI/AppSettings/VideoSettings.qml)、[GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json)、[Video.SettingsGroup.json](src/Settings/Video.SettingsGroup.json) |
| 两路媒体编排、文件命名与退出 | [GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc)、[RoukeControlManager.cc](custom/src/Gimbal/RoukeControlManager.cc) |
| 像素尺寸、DPR 与图像整理 | [GimbalPhotoCapturePolicy.cc](custom/src/Gimbal/GimbalPhotoCapturePolicy.cc)、[PulledVideoResolutionProbe.cc](custom/src/VideoManager/VideoReceiver/GStreamer/PulledVideoResolutionProbe.cc) |
| A8 会话策略 | [GimbalMediaSessionPolicy.cc](custom/src/Gimbal/GimbalMediaSessionPolicy.cc) |
| receiver 绑定、录像完成回调 | [CustomPlugin.cc](custom/src/CustomPlugin.cc)、[DualVideoManager.cc](custom/src/VideoManager/DualVideoManager.cc) |
| 录像分支 parser / mux / filesink | [GstVideoReceiver.cc](src/VideoManager/VideoReceiver/GStreamer/GstVideoReceiver.cc)：`startRecording()`、`_makeFileSink()` |
| Android JNI 与发布队列 | [AndroidMediaLibrary.cc](custom/src/Android/AndroidMediaLibrary.cc)、[QGCCustomMediaLibrary.java](custom/android/src/org/mavlink/qgroundcontrol/QGCCustomMediaLibrary.java) |

---

<a id="gimbal"></a>

### 3.6 云台姿态、控制权与模式同步

#### 3.6.1 功能归属与协议接口

**活动 MAVLink 云台。** 顶部云台栏操作 `activeVehicle.gimbalController.activeGimbal`，提供 Yaw Lock/Follow、Center、Tilt 90 和 Retract。它使用当前活动飞行器及云台的 manager component/device ID。右侧相机选择器决定相机控制栏的对象；Rouke 右侧回中与 CH14 使用独立 53022 通道，见 [3.4](#rouke)。

**一次 CH10 回中操作的执行过程。** 例如 SDK 先报告 CH10 为 1200，之后报告 1800，通道策略就识别到一次有效按下沿。协调器先读取“下一动作”状态，并固定这次请求对应的飞行器和云台；初始动作是回中。随后程序向 Gimbal Manager 申请控制权，等待命令接受且 QGC 确实取得控制权，再按当前目标的状态执行必要的预激活和最终回中。这里的 Gimbal Manager 是 MAVLink 中负责协调云台控制者和转发姿态命令的管理端。最终动作获得成功回执后，共享状态才把下一次 CH10 操作切换为俯视；按键一直保持高值时，本次按压只产生一个动作。

**模式切换怎样更新界面。** 用户选择 Lock 时，界面保存一个明确的“锁定”目标，模式控制器取得控制权后先向 MAVLink 管理端发送零角速度及锁定标志。管理端接受后，产品 A8 路由继续通过 SIYI SDK 发送显式 Lock 命令，再查询相机实际运动模式。界面在等待期间保留已经确认的模式，并显示操作仍在进行；新的回读表明确实处于 Lock 后，才结束等待并更新确认状态。这就是命令闭环：提交目标、获得命令结果、再读取设备实际状态，使点击行为、协议处理和界面结果可以逐步对应起来。

| 功能 / 对象 | 输入 | 处理与输出 |
|---|---|---|
| 顶部操作：`GimbalIndicator.qml` | 用户点击的动作、目标模式、会话版本 | 保存点击目标，组织控制权申请及动作执行，展示已确认模式和 pending |
| 姿态协调：`GimbalCenterCoordinator` | 顶部 Center、UniRC CH10 按下沿 | 按“接管 → 可选预激活 → 最终姿态 → ACK”调度异步请求 |
| CH10 交替：`Ch10GimbalActionState` | 成功动作、顶部显式动作、CH7/8 手动输入 | 维护下一动作 `Recenter/Pitch90` 与 revision |
| 模式闭环：`GimbalModeController` | Lock/Follow 目标、SDK/姿态反馈 | 维护命令 ACK、实际模式回读、样本时效及 sessionRevision |
| 原生层：`Vehicle/GimbalController/Gimbal` | 设备身份、遥测、command result | MAVLink 命令发送、控制权状态和云台数据模型 |

**MAVLink 消息对应。** 姿态与控制权命令通过原生 `Vehicle::sendMavCommand()` 编排。设备命令回执使用 `COMMAND_ACK`（ID 77），原生层解析 `command/result` 后通过 `mavCommandResult` 返回至当前事务；本地发送失败和等待超时也通过该信号返回处理结果。

| 功能 | 协议消息 / 命令 | 关键字段及取值 |
|---|---|---|
| 申请主控制权 | `COMMAND_LONG`（ID 76），`MAV_CMD_DO_GIMBAL_MANAGER_CONFIGURE`（命令编号 1001） | param1/2=QGC SYSID/COMPID；param3/4=-1 保留 secondary；param7=device ID；目标 component 为 manager component |
| 回中 | `COMMAND_LONG`（ID 76），`MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000） | param1 pitch=0°，param2 body yaw=0°；角速度参数为 NaN；param5 使用 ROLL_LOCK、PITCH_LOCK、YAW_IN_VEHICLE_FRAME；param7=device ID |
| 俯视 | `COMMAND_LONG`（ID 76），`MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000） | param1 pitch=-90°、param2 body yaw=0°；param3/4=NaN；param5=ROLL_LOCK、PITCH_LOCK、YAW_IN_VEHICLE_FRAME 标志组合；param6=0；param7=device ID |
| Lock/Follow 模式请求 | `COMMAND_LONG`（ID 76），`MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000），经 `sendRate()` 发送 | param1/2=NaN；param3 pitchRate=0、param4 yawRate=0；param5 包含 ROLL_LOCK、PITCH_LOCK，Lock 设置 YAW_LOCK、Follow 清除 YAW_LOCK；param6=0；param7=device ID |
| 收起 | 原生 `toggleGimbalRetracted(true)` | 使用原生收起标志与当前目标设备身份 |
| 模式回读（其他 MAVLink 路由） | `GIMBAL_DEVICE_ATTITUDE_STATUS`（ID 285） | 模式未确认或事务处于 `AwaitingFeedback` 时，每隔至少 2000 ms 通过 `COMMAND_LONG`（ID 76）发送 `MAV_CMD_REQUEST_MESSAGE`（命令编号 512），设置 `param1=285` 请求 `GIMBAL_DEVICE_ATTITUDE_STATUS`（ID 285）；收到匹配姿态消息后读取 yaw-lock flag |
| 模式回读（产品 A8 路由） | SIYI UDP `0x0A` | 运动模式 0=Locked、1=Follow、2=Fpv；命令为 SIYI `0x0C` 的 function 3/4 |

#### 3.6.2 CH10 按钮阈值与交替动作

**通道判定。** `UniRcChannelPolicy` 在 16 路 SDK 帧中读取 CH10。下表是代码接受区间与触发阈值；SDK 的传输及其他通道映射见 [3.7](#unirc)。

| CH10 输入 / 事件 | 判断条件 | 动作语义 |
|---|---|---|
| 可接受通道值 | 900≤CH10≤2100 | 进入按钮状态机 |
| 松开 | CH10≤1250 | 初次或重新连接后完成按钮解锁；清除 pressed 状态 |
| 过渡区间 | 1250<CH10<1750 | 保留当前按钮状态 |
| 按下沿 | CH10≥1750，且已观察到松开、当前未 pressed | 发出一次 `ch10Pressed`，进入 `requestNextCh10Action()` |
| 持续按住 | CH10≥1750，pressed 已成立 | 保持本次按压状态 |
| 数据失效 / SDK 断开 | 输入生命周期重置 | 重新等待松开完成按钮解锁 |

**下一动作状态。** 初始 `nextAction=Recenter`。共享状态机保存 revision，异步 ACK 携带的请求 revision 与当前状态版本相同才完成交替。

| 已发生的有效事件 | 下一次 CH10 动作 | 状态更新入口 |
|---|---|---|
| 初始创建、活动目标重设 | Center：pitch=0°，body yaw=0° | `reset()` |
| CH10 回中收到成功 ACK | Tilt 90：pitch=-90°，body yaw=0° | `commandAccepted(Recenter, revision)` |
| CH10 俯视收到成功 ACK | Center | `commandAccepted(Pitch90, revision)` |
| 顶部 Center 已发出 | Tilt 90 | `recenterCommandDispatched()` |
| 顶部 Tilt 90 或 Yaw 模式操作已发出 | Center | `pitch90CommandDispatched()` / `yawLockCommandDispatched()` |
| CH7/CH8 手动姿态输入 | Center | `manualAttitudeInputDetected()`；任一通道<1400 或>1600，且该值在900～2100内 |
| 当前请求拒绝或超时 | 保留下一动作 | 本次事务结束；后续按键仍请求该动作 |

CH7/8 在本策略中的用途是识别手动姿态操作并复位 CH10 交替状态。每次显式状态更新递增 revision；较早的异步结果按其原请求版本完成处理。

#### 3.6.3 接管、预激活与最终姿态时序

**请求快照。** `_beginRequest()` 固定 Vehicle、GimbalController、Gimbal、manager component、动作、generation 和 CH10 revision，连接本次命令结果及对象生命周期。每次显式姿态请求发送一次 CONFIGURE，并同时等待该请求接受和实际控制权成立。

<a href="docs/assets/custom-development/diagrams/13-gimbal-ownership-center.svg"><img src="docs/assets/custom-development/diagrams/13-gimbal-ownership-center.svg" alt="共享云台姿态控制事务" width="50%" /></a>

| 协调器 Phase | 执行方法与数据 | 完成条件 / 时限 |
|---|---|---|
| `Idle` | 无当前姿态请求 | 有效操作进入接管阶段 |
| `WaitingForOwnership` | `_reviewRequest()` 汇总 CONFIGURE 结果和 `_ownershipChanged()` | CONFIGURE 接受，且 QGC 持有控制权、其他控制者未持权 |
| `WaitingForPrimerAck` | `_sendPrimer()` 将当前 pitch 限制至[-90°,0°]，选取范围内约1°偏移，body yaw=0° | 对应 PITCHYAW ACK 接受 |
| `SettlingPrimer` | 保持目标上下文和控制权 | 400 ms 后发送最终回中 |
| `WaitingForFinalAck` | `_sendFinalCenter()` 或 `_sendPitch90()` | 匹配 Vehicle、manager component、PITCHYAW 命令的成功结果；最终 ACK 等待4000 ms |

**阶段时限。** 接管与回中准备阶段总等待为 10000 ms；最终姿态发出后使用独立 4000 ms ACK 定时器。切换车辆／云台、对象释放、控制权丢失和显式取消会结束当前事务并释放连接与快照。

**预激活条件。** 标记以 `Vehicle SYSID:manager component:device ID` 为键保存。首次绑定或开始回中时尚未取得控制权，以及运行中观察到控制权丢失，都会登记该目标。重新接管后，带标记的回中先发送预激活姿态：将当前 pitch 限制到 `[-90°,0°]`，无有效数值时使用 `0°`；pitch≤−2° 时加 `1°`，否则减 `1°`，body yaw 为 `0°`。收到 ACK 后等待 400 ms，再发最终回中；最终成功 ACK 清除标记。俯视直接发送 `pitch=-90°`。

**顶部动作分工。** Center 进入上述 C++ 协调器；Tilt 90、Retract 和 Lock/Follow 由 QML 的 `_dispatchOwnershipAction()`、`_reviewPendingOwnership()`、`_invokeOwnershipAction()` 完成目标保存、接管和调用。`CustomPlugin` 将新姿态请求连接到 `cancelModeCommand()`，使姿态操作与模式事务共享动作顺序。

#### 3.6.4 模式反馈路由与有效期

**模式身份匹配。** `GimbalModeController::_bindVehicle()` / `_bindGimbal()` 跟随当前活动目标，`_publish()` 发布 `Unknown/Follow/Locked/Fpv`，`_applyToNative()` 同步原生 yawLock 属性。

| 路由 | 身份与配置条件 | 实际模式来源 |
|---|---|---|
| 产品 A8 | Vehicle component=1、manager component=1、device ID=154 | SIYI `0x0A` 运动模式 |
| A8 SDK 查询启用 | `Vehicle component=1`、`manager component=1`、`device ID=154`；活动 Vehicle 链路正常、A8 `enabled=true`、当前车辆数=1、云台数=1 | 将唯一配置的 SDK 端点关联到该 MAVLink 云台 |
| 其他集成云台 | 1≤device ID≤6；匹配 system、manager component、消息 device ID | `GIMBAL_DEVICE_ATTITUDE_STATUS`（ID 285）的 yaw-lock flag |
| 其他独立设备 | device ID>6；消息 component=device ID，消息内 device ID=0 | `GIMBAL_DEVICE_ATTITUDE_STATUS`（ID 285）的 yaw-lock flag 及设备 `time_boot_ms` 序列 |

**查询事务。** 产品 A8 的每次 `requestGimbalMode(requestId)` 创建独立 UDP 本地端口，仅发送 `0x0A` 查询。响应要求来源 IP、来源端口均匹配 SDK 端点，接收时查询年龄≤1500 ms，payload 合法且为对应 ACK；通过 requestId 交给当前模式查询。普通相机轮询使用自身 socket。

| 时间参数 | 数值 | 驱动内容 |
|---|---|---|
| 状态检查周期 | 250 ms | 检查连接、样本有效性、待处理模式命令 |
| 模式查询间隔 | 2000 ms | A8 周期回读；其他路由在未知或待回读时请求ID285 |
| 模式样本有效期 | 3500 ms | 超期发布 Unknown；新有效样本重新建立显示 |
| Lock/Follow ACK 等待 | 5000 ms | 等待目标 manager 的 PITCHYAW 接受结果 |
| 命令稳定等待 | 400 ms | 建立新的模式回读时间边界 |
| Lock/Follow 回读等待 | 5000 ms | 等待边界之后的实际模式匹配 |

会话路由或目标变化时 `_reset()` 递增 `sessionRevision`，清除样本与当前事务并通知 QML。Unknown 是没有有效模式样本的状态；FPV 保持其独立枚举显示。

#### 3.6.5 Lock/Follow 命令闭环

**显式目标提交。** 用户点击时保存目标 `locked` 和 `sessionRevision`；`requestYawLock()` 确认会话、控制权和目标 component 的命令状态后，将原生 pitchRate/yawRate 置0，调用 `sendRate()` 发送模式请求，并结束原有非零速率的周期发送。

<a href="docs/assets/custom-development/diagrams/14-gimbal-mode-feedback.svg"><img src="docs/assets/custom-development/diagrams/14-gimbal-mode-feedback.svg" alt="A8 云台偏航锁定与跟随控制" width="50%" /></a>

| 事务状态 | 处理步骤 | 完成 / 退出条件 |
|---|---|---|
| `Idle` | 等待显式用户目标 | 有效请求进入 `AwaitingAck` |
| `AwaitingAck` | 关联 Vehicle、component、command=1000；`IN_PROGRESS` 继续等待 | 接受后仍持权，产品 A8 再发送显式 SIYI Lock/Follow，然后进入回读 |
| `AwaitingFeedback` | 保存 queryNotBefore 边界并读取新样本 | 样本时间满足边界、模式等于目标且仍持权，完成确认 |
| 事务结束 | 清除 commandPending，成功保持已确认模式；失败经 commandFailed 通知界面 | 拒绝、超时、失权、路由变化或新的姿态操作均结束本次等待 |

**显示与控制字段。** 等待期间原生 yawLock 可承载发送目标；UI 的模式标签以已确认样本为来源。姿态角、Lock/Follow 模式和双罗盘方位角分别维护；方位角参考系及换算见 [3.8 双罗盘](#compass)。

#### 3.6.6 源码定位

| 功能定位 | 源码入口 |
|---|---|
| 顶部控件与控制权动作 | [GimbalIndicator.qml](custom/src/UI/toolbar/GimbalIndicator.qml) |
| 接管、预激活及最终姿态 ACK | [GimbalCenterCoordinator.cc](custom/src/Gimbal/GimbalCenterCoordinator.cc)、[GimbalCenterCoordinator.h](custom/src/Gimbal/GimbalCenterCoordinator.h) |
| CH10 交替状态与版本 | [Ch10GimbalActionState.h](custom/src/Gimbal/Ch10GimbalActionState.h) |
| CH7/8 检测与 CH10 按下沿 | [UniRcChannelPolicy.cc](custom/src/Android/UniRcChannelPolicy.cc)、[UniRcChannelController.cc](custom/src/Android/UniRcChannelController.cc) |
| 模式来源及事务闭环 | [GimbalModeController.cc](custom/src/Gimbal/GimbalModeController.cc) |
| A8 模式命令与专用查询 | [GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc)、[SiyiSdk.cc](custom/src/Gimbal/SiyiSdk.cc)、[SiyiProtocol.cc](custom/src/Gimbal/SiyiProtocol.cc) |
| 原生命令参数和控制权 | [GimbalController.cc](src/Gimbal/GimbalController.cc)、[Gimbal.h](src/Gimbal/Gimbal.h)、[Vehicle.cc](src/Vehicle/Vehicle.cc) |
| 对象创建和事务互联 | [CustomPlugin.cc](custom/src/CustomPlugin.cc) |

---

<a id="unirc"></a>

### 3.7 UniRC SDK 遥控通道与图传遥测

#### 3.7.1 接口、配置与数据分发

**模块职责。** `UniRcChannelController` 在 Android 遥控器上接收 16 路 SDK 通道数据，使用 `UniRcChannelPolicy` 处理 A8 输入，使用 `RoukeGimbalController` 处理载荷三轴速度与回中，并通过 `rawChannelsReceived` 向 4G 飞控控制模块提供原始通道帧。同一 SDK 连接还接收 `0x44` 图传质量遥测，由 `UniRcLinkStatus` 独立管理有效期。

| 设置或物理接口 | 默认值与枚举 | 生效方式 |
|---|---|---|
| `uniRcChannelControlEnabled` | `true` | 启停 SDK 通道流与图传查询；关闭时释放现有动作和传输 |
| `uniRcSdkInterface` | `1=UART2`；`0=Bluetooth` | 修改后关闭旧接口，再连接所选接口 |
| `uniRcSdkBluetoothAddress` | `41:42:9E:3D:A5:D2` | RFCOMM 目标 MAC；由设置页持久化 |
| UART2 | `/dev/ttyHS2`，115200 bit/s，8 数据位、无校验、1 停止位，无流控 | `UniRcSerialPort` 用 POSIX 非阻塞 I/O、`termios` 和 `QSocketNotifier` 收发 |
| Bluetooth | 经典蓝牙 RFCOMM，SerialPort 服务 | 使用 `uniRcSdkBluetoothAddress` 的 MAC；Android 蓝牙权限已授予、蓝牙已开启且设备已在系统中配对后，由 `QBluetoothSocket::connectToService()` 建立读写连接 |
| `uniRcZoomDirectionReversed` | `false` | 仅交换 CH9 的放大、缩小方向 |

**运行入口。** “应用设置 → 飞行视图 → UniRC SDK”配置上述 Fact 并显示 `channelValues`。控制器在 Android、功能启用、应用前台且未退出时运行。`uniRcSdkInterface=1` 时由 `UniRcSerialPort` 打开 `/dev/ttyHS2`，值为 `0` 时由 `QBluetoothSocket` 连接所配置 MAC 的 SerialPort 服务。Android USB Host 外接串口由 `QGCUsbSerialManager.java` 管理。

<a href="docs/assets/custom-development/diagrams/15-unirc-dispatch.svg"><img src="docs/assets/custom-development/diagrams/15-unirc-dispatch.svg" alt="UniRC 遥控通道与图传遥测分发" width="50%" /></a>

#### 3.7.2 SDK 帧格式与连接时序

**通道帧编码。** 多字节整数字段采用小端序，CRC 为 CRC16/XMODEM，覆盖 CRC 之前的全部帧字节。`StreamParser` 保留半帧、提取连续帧并重新定位 `55 66` 帧头；解析层接受的最大 payload 为 512 字节。

| 字节偏移 | 字段 | 长度 | 请求/回复规则 |
|---|---|---|---|
| 0～1 | 帧头 | 2 | 固定 `55 66` |
| 2 | `control` | 1 | 请求 `1`；周期通道上报 `0`；图传查询应答 `2` |
| 3～4 | `length` | 2 | payload 长度，LE16；完整帧长度为 `length+10` |
| 5～6 | `sequence` | 2 | LE16 序号 |
| 7 | `command` | 1 | `0x42` 通道数据；`0x44` 图传信息 |
| 8 起 | `payload` | 可变 | `0x42` 请求携带 1 字节频率码；上报为 32 字节，即 16 个 LE `int16` |
| 末尾 2 字节 | `CRC16` | 2 | LE16 校验值 |

**订阅与超时。** `_startChannelStream()` 选择频率码 `5`（20 Hz），连续发送三份开启请求；正常关闭发送三份频率码 `0` 的关闭请求。UART2 的短写和 `EAGAIN` 使用发送缓存续写，缓存上限 64 KiB。

| 阶段 | 时限/周期 | 驱动方法与状态变化 |
|---|---|---|
| Bluetooth 建连 | 10 s | `_connectBluetooth()`；到期进入重连流程 |
| 首次请求完成本地写出 | 最长 10 s | `_transportBytesWritten()` → `_markChannelRequestTransmitted()` |
| 请求写出后等待第一帧通道 | 1.5 s | 接到合法 `CTRL=0/CMD=0x42/length=32` 后建立 `sdkRouteActive` |
| 连续通道输入有效期 | 350 ms | 每个合法通道帧刷新 watchdog，数值相同也续期 |
| 失败重连间隔 | 10 s | `_scheduleTransportFailure()` 关闭旧传输，运行条件满足时重新连接 |
| 蓝牙权限/电源条件重查 | 3 s | 权限请求未在等待且运行条件仍满足时，重新执行 `_reconcile()` |
| A8 连续变倍启动尝试 | 250 ms | 当前方向仍有效但能力尚未就绪时，按最新输入重新尝试启动 |
| Bluetooth 关闭窗口 | 1 s | 等待接口关闭后完成资源释放 |
| 图传信息查询 | 1 s | 已建立通道流且发送队列空闲时发送单份 `0x44` 请求 |
| 图传遥测有效期 | 3 s | 合法 `0x44` 回复续期；与 350 ms 通道 watchdog 分别计时 |

#### 3.7.3 CH1～CH16 功能与触发区间总表

**数值口径。** SDK payload 使用 `int16` 表示 PWM 通道数值；业务控制接受区间为闭区间 `[900,2100]`。Rouke 三轴按 `1050～1950`、中值 `1500` 进行行程映射；位于 `[900,1049]` 或 `[1951,2100]` 的合理输入按满行程饱和。这里的业务接受范围、标称映射端点和动作阈值是三组不同参数。数组下标为 `CH编号-1`。

| 通道 / 数组下标 | 功能归属 | 具体输入区间与触发规则 | 输出及初始条件 |
|---|---|---|---|
| CH1～CH6 / 0～5 | 4G 飞控遥控输入 | 每路接受 `[900,2100]` 的整数；要求整帧 16 路全部有效 | QGC 前台且 4G 飞控路由就绪后，每 50 ms 通过 `RC_CHANNELS_OVERRIDE`（ID 70）的 `chan1_raw`～`chan6_raw` 发送原值；操纵轴和开关功能由飞控 RC 映射参数决定 |
| CH7 / 6 | A8 yaw 偏转通道；QGC 检测手动姿态操作 | `[900,1399]` 或 `[1601,2100]` 判定为手动偏转操作；`[1400,1600]` 为中位检测区间 | A8 通道策略通过校验后，调用 `noteManualAttitudeInput()`，将共享 CH10 的下一动作设为 `Recenter` 并更新 revision；同帧 CH10 按下沿随后读取该状态 |
| CH8 / 7 | A8 pitch 俯仰通道；QGC 检测手动姿态操作 | `[900,1399]` 或 `[1601,2100]` 判定为手动俯仰操作；`[1400,1600]` 为中位检测区间 | A8 通道策略通过校验后，调用 `noteManualAttitudeInput()`，将共享 CH10 的下一动作设为 `Recenter` 并更新 revision；同帧 CH10 按下沿随后读取该状态 |
| CH9 / 8 | A8 连续变倍 | `[900,1474]` 缩小；`[1475,1525]` 停止；`[1526,2100]` 放大；`uniRcZoomDirectionReversed=true` 交换放大与缩小方向 | 启动或恢复后先进入中位解锁；SDK 在线、视频会话和倍率能力就绪后，调用 `startUniRcZoom()`；回中位清除本次方向，已有 UniRC 连续动作时调用 `stopUniRcZoom()` 并发送 `0x05=0`；运动使用 SIYI `0x05/0x0F`，倍率回读使用 `0x18` |
| CH10 / 9 | A8 回中／向下俯视 90°，操作当前活动 MAVLink 云台 | `[900,1250]` 释放；`[1251,1749]` 保留按钮状态；`[1750,2100]` 按下 | 首次先释放，之后每个按下沿触发一次；回中目标为 `pitch=0°、body yaw=0°`，俯视目标为 `pitch=-90°、body yaw=0°`；最终成功 ACK 且 revision 有效后切换下一动作 |
| CH11 / 10 | Rouke yaw 偏转速度 | 接受 `[900,2100]`；按 `1050～1950` 饱和映射；`[1400,1600]` 停轴；默认 `[900,1399]` 为负、`[1601,2100]` 为正 | CH11、CH12、CH13 同时进入中位后解锁；`roukeYawSpeedLimit=350` 为最大 10 档；`roukeYawReversed=true` 交换方向；50 ms 三轴报文中的 `yaw_speed` 按杆量更新 |
| CH12 / 11 | Rouke pitch 俯仰速度 | 接受 `[900,2100]`；按 `1050～1950` 饱和映射；`[1400,1600]` 停轴；默认 `[900,1399]` 为负、`[1601,2100]` 为正 | CH11、CH12、CH13 同时进入中位后解锁；`roukePitchSpeedLimit` 的 JSON 默认值为 105，即最大 3 档；`roukePitchReversed=true` 交换方向；50 ms 三轴报文中的 `pitch_speed` 按杆量更新 |
| CH13 / 12 | Rouke roll 横滚速度 | 接受 `[900,2100]`；按 `1050～1950` 饱和映射；`[1400,1600]` 停轴；`[900,1399]` 为正、`[1601,2100]` 为负 | CH11、CH12、CH13 同时进入中位后解锁；`roukeRollSpeedLimit=350` 为最大 10 档，代码固定反向；50 ms 三轴报文中的 `roll_speed` 按杆量更新，拨轮回到中位输出 0 |
| CH14 / 13 | Rouke 云台角度回中 | `[900,1250]` 释放；`[1251,1749]` 保留按钮状态；`[1750,2100]` 按下 | 首次先释放；按下沿结束速度输出，此前存在运动时先发送三轴全零，再发送一次 `gimbal_center`；回中事务结束后，三轴需同时回到中位再开始速度控制 |
| CH15 / 14 | 4G Hold／Return 飞行模式切换 | 实机挡位为 1200／1700；`[900,1499]` 为 Return 挡，`[1501,2100]` 为 Hold 挡；1500 保留已记录挡位 | QGC 前台、整帧有效且 4G 转发已建立后，首个非 1500 样本记录基准；高转低发送一次 Return、低转高发送一次 Hold，消息为 `SET_MODE`（ID 11）；通过 5 s 内的飞控 `HEARTBEAT`（ID 0）确认模式 |
| CH16 / 15 | 4G 飞控遥控输入 | 接受 `[900,2100]` 的整数；要求整帧 16 路全部有效 | QGC 前台且 4G 飞控路由就绪后，每 50 ms 通过 `RC_CHANNELS_OVERRIDE`（ID 70）的 `chan16_raw` 发送原值；通道功能由飞控 RC 映射参数决定 |

**模块实现位置。** A8 的 CH7～CH10 操作见 [3.3.6 遥控通道](#a8-rc-channels)；Rouke 的 CH11～CH14 操作、速度公式与停控事务见 [3.4.10 遥控通道](#rouke-rc-channels)、[3.4.11 速度换算](#rouke-speed-mapping)、[3.4.12 刷新与回中](#rouke-gimbal-transactions)；4G 的 CH15 模式请求与回读见 [3.11.4 Hold／Return](#cellular-ch15)。

**并行分发。** CH7～CH15 的专用逻辑与 4G 原始转发同时存在，ID70 仍携带全部 CH1～CH16。A8 的 CH9/10 有效性、Rouke 的 CH11/12/13 有效性分别判断；CH14 缺失或越界时复位其按钮状态，三轴合法输入仍可工作。CH7/8 越界值不计为手动操作；CH9 或 CH10 越界会复位 A8 变倍/按钮状态。

**CH10 动作顺序。** 同帧先处理 CH7/8 手动操作，再处理 CH10 按下沿，因此手动操作后的首次按键请求回中。共享协调器通过事务 revision 与成功结果推进交替；取消、忙碌、拒绝或超时均维持当前下一动作。UI 顶部姿态操作与 CH10 共用该状态，详见 [3.6](#gimbal)。

#### 3.7.4 图传遥测字段与界面映射

**0x44 回复解析。** 应答要求 `CTRL=2`、`CMD=0x44`、payload 恰为 8 字节且 CRC 正确，按当前传输接收；不要求回显查询 SEQ。

| payload 偏移 | 字段与类型 | 转换/接受范围 | 界面用途 |
|---|---|---|---|
| 0～1 | `video_up`，uint16 LE | 原值 / 10 → Kbps | 后端保留上行速率 |
| 2～3 | `video_down`，uint16 LE | 原值 / 10 → Mbps | 后端保留下行速率 |
| 4 | `channel`，uint8 | 1～16 | 后端保留无线信道 |
| 5～6 | `signal_strength`，int16 LE | 0～100 | 强度百分比；格数为 `floor(strength/20)`，0～5 格 |
| 7 | `signal_quality`，signed8 补码 | -15～30 | 弱：-15～4；中：5～9；强：10～30 |

**显示状态。** 合法图传应答刷新独立 3 s 有效期；相同值续期但不重复通知 UI。顶部入口位于活动车辆的云台指标之前，要求飞控链路在线；SDK 图传查询本身独立运行。有效 0% 显示红色空心图标，未知/失鲜显示灰色空心图标与 `--`。详情页展示强度百分比和“质量等级（原始值）”，按窗口宽度与 `TextMetrics` 测量居中排列。

| 状态属性 | 数据来源和含义 |
|---|---|
| `bluetoothConnected` / `uartConnected` / `transportConnected` | 本地传输已建立 |
| `sdkRouteActive` | 当前会话收到合法 0x42 通道帧 |
| `channelInputActive` | A8 CH9/10 处于业务接受范围 |
| `channelValues` | 最新合法通道帧中的 16 路实际值 |
| `UniRcLinkStatus::available` | 3 s 内接到合法 0x44 图传回复 |
| `diagnosticStage/diagnosticSummary/lastError` | 当前连接、请求写出、首帧、运行或失败阶段 |

**关闭和恢复。** `_inputWatchdogExpired()` 先读取已到达的传输缓冲，再判定是否失鲜。禁用、后台、接口切换或断线时清空 parser、图传状态并取消业务输入；正常关闭先停止本地动作，再发送 SDK Off 请求。恢复后重新满足 CH9 中位、CH10 释放、Rouke 三轴中位及 CH14 释放条件；4G CH15 则重新建立首帧挡位基准。

#### 3.7.5 源码入口

| 文件 | 关键入口与实现内容 |
|---|---|
| [UniRcChannelController.cc](custom/src/Android/UniRcChannelController.cc) | `_reconcile()`、`_handleChannelPacket()`、输入 watchdog、0x44 查询及三组通道路由 |
| [UniRcProtocol.cc](custom/src/Android/UniRcProtocol.cc) | CRC、SDK 帧构造、流式拆帧、16 通道与图传字段解析 |
| [UniRcSerialPort.cc](custom/src/Android/UniRcSerialPort.cc) | UART2 termios、非阻塞 I/O、短写缓存和句柄释放 |
| [UniRcChannelPolicy.h](custom/src/Android/UniRcChannelPolicy.h)、[实现](custom/src/Android/UniRcChannelPolicy.cc) | CH7/8 手动检测、CH9 中位/方向、CH10 双阈值边沿 |
| [RoukeGimbalController.cc](custom/src/Gimbal/RoukeGimbalController.cc)、[RoukeGimbalSpeed.h](custom/src/Gimbal/RoukeGimbalSpeed.h) | CH11～14、方向、档位、50 ms 刷新、350 ms 失鲜、回中仲裁 |
| [GimbalCenterCoordinator.cc](custom/src/Gimbal/GimbalCenterCoordinator.cc)、[Ch10GimbalActionState.h](custom/src/Gimbal/Ch10GimbalActionState.h) | CH10 与 UI 共享姿态动作及下一动作状态 |
| [UniRcOverrideController.cc](custom/src/Comms/UniRcOverrideController.cc)、[UniRcFlightModePolicy.h](custom/src/Comms/UniRcFlightModePolicy.h) | 4G ID70 原始通道转发与 CH15 Hold/Return 边沿 |
| [UniRcLinkStatus.cc](custom/src/Android/UniRcLinkStatus.cc) | 图传质量分档和独立有效期 |
| [GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json) | 接口、MAC、方向、三轴速度默认值及可调范围 |
| [UniRcLinkIndicatorPage.qml](custom/src/QmlControls/UniRcLinkIndicatorPage.qml)、[UniRcLinkIndicator.qml](custom/src/UI/toolbar/UniRcLinkIndicator.qml) | 图传详情布局和顶部状态显示 |

---

<a id="compass"></a>

### 3.8 飞行器航向与云台世界方位角双罗盘

#### 3.8.1 显示入口与数据来源

**双罗盘覆盖层。** `FlyViewCustomLayer` 创建上下两个 `FlyViewCompassBar`。底部显示飞行器航向，顶部显示当前 A8 云台光轴的世界方位角；角度计算由 C++ Provider/Policy 完成，QML 负责方位归一化、刻度和布局。

**两条罗盘分别回答什么问题。** 底部罗盘表示无人机机头朝向，顶部罗盘表示当前 A8 镜头实际指向的世界方位。无人机向右转而云台保持 Lock 时，底部航向会随机体改变，顶部方位可以保持原来的方向；在 Follow 模式下，镜头随云台运动后的朝向也会反映到顶部。因此顶部显示需要把云台姿态放到以地理北向为参照的统一坐标系中，才能与底部航向进行比较。两个显示开关、数据来源和有效状态分别维护，顶部还跟随 A8 是否处于主画面决定是否显示。

**相对角怎样转换为世界方位。** 云台反馈可能是相对机体的姿态，也可能已经使用世界坐标。Provider 先根据报文标志和当前产品约定选择参考系；相对机体的反馈再结合有效的 `delta_yaw` 或飞控航向进行转换。四元数在这里用于表示三维姿态，Policy 完成参考系旋转后再取出最终方位角。QML 收到的是已经计算好的世界角度，只负责绘制，例如把接近北向的 358° 到 2° 显示成连续跨越北向的刻度移动。这样，姿态计算集中在 C++，界面布局或字号变化只影响绘制，不参与角度推算。

| 功能 | 设置键与默认值 | 数据来源 | 显示条件 |
|---|---|---|---|
| 底部航向条 | `FlyView/showHeadingCompassBar=false` | `activeVehicle.heading.rawValue` | 开关开启、覆盖层可见、活动车辆存在且 heading 为有限数 |
| 顶部云台方位角条 | `FlyView/showGimbalHeadingCompassBar=false` | `gimbalAzimuthProvider.absoluteYaw` | 开关开启、A8 Video 1 为主画面、三维视图关闭、活动云台存在、车辆链路正常且 Provider 有效 |

两个开关位于“应用设置 → 飞行视图 → Instrument Panel”，为 bool Fact，即时生效。视频全屏时覆盖层隐藏。顶部显隐跟随实际主画面，与相机控制栏当前手动选择分别维护。

#### 3.8.2 MAVLink 数据、设备匹配与时效

**姿态接收链。** `CustomPlugin::mavlinkMessage()` 将消息交给 `GimbalAzimuthProvider::handleMavlinkMessage()`；Provider 按 Vehicle、component、gimbal device 匹配样本，通过 `GimbalHeadingTelemetry` 取得世界航向参考，调用 `GimbalAzimuthPolicy::calculate()` 后发布 `valid/absoluteYaw/usingDeltaYaw/referenceSource`。

| MAVLink 输入 | 使用字段／换算 | 作用与选择规则 |
|---|---|---|
| `GIMBAL_DEVICE_ATTITUDE_STATUS`（ID 285） | 四元数 `q=[w,x,y,z]`、`flags`、`delta_yaw`（rad）、设备标识和 `time_boot_ms`（ms） | 云台姿态；记录扩展字段存在、支持及可用状态 |
| `ATTITUDE`（ID 30） | `yaw × 180/π`，`time_boot_ms` | 高精度机体航向候选 |
| `ATTITUDE_QUATERNION`（ID 31） | 从姿态四元数计算 yaw，`time_boot_ms` | 与 ATTITUDE（ID 30）按物理样本时间比较；同时间优先四元数 |
| `HIGH_LATENCY`（ID 234） | `heading` 每计数 0.01°，接受 `[0,36000]`，计算 `heading/100.0°` | 高延迟航向后备源 |
| `HIGH_LATENCY2`（ID 235） | `heading` 每计数 2°，接受 `[0,180]`，计算 `heading×2.0°` | 高延迟航向后备源 |

**有效期与序列。** 云台样本及各飞控航向源独立使用单调时钟计龄，年龄 **≤2000 ms** 有效，超过则过期。重复或乱序设备时间戳不延长样本有效期；航向设备时钟发生大于 1000 ms 的回退时按新的启动周期清理样本。Provider 重新计算与发布活动设备结果，界面使用计算后的有效性。

<a href="docs/assets/custom-development/diagrams/16-dual-compass.svg"><img src="docs/assets/custom-development/diagrams/16-dual-compass.svg" alt="云台绝对方位与飞控航向显示" width="50%" /></a>

#### 3.8.3 参考系转换与角度示例

**四元数转换。** 记归一化云台反馈为 `q`，`qz(θ)` 为绕世界 Z 轴旋转 θ 弧度的四元数；`yaw(q)` 输出角度。`delta_yaw` 已为弧度，飞控 `heading` 先乘 `π/180` 再构造 `qz`；结果统一为 `wrap180()` 的 `[-180°,180°)` 区间。

| 输入参考系与字段条件 | 计算规则 | `referenceSource` 对应含义 |
|---|---|---|
| 显式 `YAW_IN_EARTH_FRAME` | `wrap180(yaw(q))` | 设备直接上报世界参考姿态 |
| 显式 `YAW_IN_VEHICLE_FRAME` 且 `delta_yaw` 有效 | `wrap180(yaw(qz(delta_yaw) × q))` | 使用协议提供的世界参考偏移 |
| 显式 Vehicle frame，`delta_yaw` 不可用，飞控航向新鲜 | `wrap180(yaw(qz(heading×π/180) × q))` | 以飞控航向补齐世界参考 |
| 当前 A8 无显式 frame 标志 | `legacyYawReference=VehicleHeading`、`legacyYawReversed=false`；等价于 `wrap180(heading + feedbackYaw)` | 当前安装约定下的机体相对反馈 |
| 四元数无效、两种显式 frame 标志同时置位或所需参考缺失 | `valid=false` | 该次样本不发布为可显示方位角 |

当前 A8 反馈约定为右转 yaw 正、左转 yaw 负；Follow 与 Lock 使用同一参考系换算。安装约定集中在后端，QML 接收统一世界角度。

| 示例状态 | 飞控 heading | 相对 feedbackYaw | 世界方位角 |
|---|---:|---:|---:|
| 初始朝向 | 100° | +20° | 120° |
| Lock 保持光轴方向，机体右转 | 130° | −10° | 120° |
| 之后遥控云台再右转 15° | 130° | +5° | 135° |

**底部航向时效。** 底部罗盘直接绑定原生 `Vehicle.heading`，没有额外的 2000 ms 样本计时；顶部罗盘使用 Provider 的独立样本时效和整车通信状态。

#### 3.8.4 刻度绘制与布局计算

**方位刻度。** 显示层把角度归一化为 `[0°,360°)`：北为 0°，东为 90°，南为 180°，西为 270°。Repeater 生成中心附近 **11 个、间隔 45°** 的方位标签；指针固定，刻度随航向滚动。

```text
标签 x = 条宽/2 + (标签未环绕角 − 当前航向) × 条宽/360 − 标签宽/2
```

使用未环绕标签角保持北向跨越时的连续滚动。顶部 Loader 通过 `Qt.binding()` 绑定 `absoluteYaw`，前缀为“Gimbal”；底部保留组件原生 heading 绑定。

**空间分配。** 顶部按左右工具 inset 和右侧相机栏占用计算可用宽度并居中；底部按整个飞行页宽度收缩。`QGCToolInsets` 仅计入可见罗盘，关闭开关后释放对应占用。这两条罗盘属于 QGC 界面覆盖层，本地视频录像由压缩码流分支生成。

#### 3.8.5 代码入口

| 功能 | 源码定位 | 关键方法／属性 |
|---|---|---|
| 设置 | [FlyViewCustom.SettingsGroup.json](custom/src/Settings/FlyViewCustom.SettingsGroup.json) | 两个默认关闭的显示 Fact |
| 设备、样本及过期 | [GimbalAzimuthProvider.cc](custom/src/Gimbal/GimbalAzimuthProvider.cc) | `handleMavlinkMessage()`、`_publishActiveSample()`、`_publishResult()` |
| 航向样本选择 | [GimbalHeadingTelemetry.cc](custom/src/Gimbal/GimbalHeadingTelemetry.cc) | `update()`、`heading()`、2000 ms 时效 |
| 姿态数学 | [GimbalAzimuthPolicy.cc](custom/src/Gimbal/GimbalAzimuthPolicy.cc) | `calculate()`、四元数乘法、`wrap180()` |
| 显隐与几何 | [FlyViewCustomLayer.qml](custom/src/FlightDisplay/FlyViewCustomLayer.qml)、[FlyView.qml](custom/src/FlightDisplay/FlyView.qml) | `a8VideoIsMain`、Loader、inset |
| 刻度与文本 | [FlyViewCompassBar.qml](custom/src/FlightDisplay/FlyViewCompassBar.qml) | `_normalize()`、`_directionLabel()`、`_indicatorText()` |

---

<a id="power"></a>

### 3.9 电源系统、燃料电池与燃料遥测

#### 3.9.1 入口、对象及遥测分工

**从界面理解几类电源数据。** 顶部电源入口集中显示电池电压、功率及燃料电池状态，Fuel 入口显示燃料余量；打开电源详情后，还能查看 FCS 的工作阶段、控制结果和机载电脑补充的测量值。这些数据由不同协议输入：电池和燃料余量来自 Vehicle 的原生遥测，FCS 控制状态来自飞控的专用消息，温度、压力等扩展数据通过机载电脑的 UDP 接口进入。页面把它们排列在一起，每个字段仍按自身消息的单位、有效位和更新时间显示。

**电源系统入口。** `CustomFirmwarePlugin::toolIndicators()` 将原生 Battery 入口替换为 `PowerSystemIndicator`，在其后插入 `FuelStatusIndicator`。点击电源图标打开 `PowerSystemIndicatorPage`，页面同时承载电池参数、燃料电池控制和机载电脑遥测。电池概览绑定活动 Vehicle 的第一块电池 `vehicle.batteries.get(0)`。

| 功能 | 数据源与状态对象 | 界面和计算结果 |
|---|---|---|
| 供电电压与功率 | 原生 `Vehicle.batteries` 的首块电池 | 顶部显示 V 与 W，功率为 `voltage × current` |
| 电池低压档位 | 电池 `chargeState`、电压与 `UAVCAN_POW_*` 参数 | 计算当前图标颜色；详情提供阈值和低电量动作编辑 |
| 燃料电池设备控制 | `FuelCellControllerManager` | 电源详情显示设备状态、控制操作和请求结果 |
| 机载电脑直连遥测 | `FuelCellTelemetry`，地址由 `FuelCellTelemetrySettings` 提供 | 电源详情内独立的燃料电池测量数据 |
| 燃料余量 | 原生 `Vehicle.fuelStatus`，`FUEL_STATUS`（ID 371） | Fuel 图标、剩余百分比、剩余数量和详情 |
| 发电机母线告警 | `Vehicle.generator.busVoltage`，`GENERATOR_STATUS`（ID 373） | 飞行页独立告警条，按阈值与持续时间转换状态 |

<a href="docs/assets/custom-development/diagrams/17-power-telemetry.svg"><img src="docs/assets/custom-development/diagrams/17-power-telemetry.svg" alt="电源与燃料遥测功能框图" width="50%" /></a>

#### 3.9.2 电池测量、低压档位与参数编辑

**顶部测量值。** 车辆存在且不是离线编辑 Vehicle 时提供电源入口。测量显示要求 `vehicleLinkManager.communicationLost=false`，并且所用 Fact 是有限数；电压使用 Fact 格式，功率取整为 W。数据不可用时分别显示 `— V`、`— W`。

**低压等级计算。** `batteryState()` 首先保留设备上报的 FAILED、UNHEALTHY、CHARGING。其余状态在电压有效且 `LOW > CRITI > EMERG > 0` 时按下表计算；阈值条件不足时显示飞控 `chargeState`。

| 电压条件 | 电池档位 | 图标颜色 |
|---|---|---|
| `V < EMERG` | EMERGENCY | 红 |
| `EMERG ≤ V < CRITI` | CRITICAL | 橙 |
| `CRITI ≤ V < LOW` | LOW | 黄 |
| `V ≥ LOW` | OK | 绿 |
| FAILED 或 UNHEALTHY | 保留飞控上报状态 | 红 |
| CHARGING／UNDEFINED 等其他状态 | 保留相应状态 | 主题文字色 |

| 飞控参数 | custom 元数据默认值 | 单位与编辑属性 | 运行时用途 |
|---|---:|---|---|
| `UAVCAN_POW_LOW` | 47.4 | V；2 位小数；步进 0.1；飞控重启标记 | 正常与低压分界 |
| `UAVCAN_POW_CRITI` | 45.6 | V；2 位小数；步进 0.1 V；飞控重启标记 | 低压与严重低压分界 |
| `UAVCAN_POW_EMERG` | 44.4 | V；2 位小数；步进 0.1 V；飞控重启标记 | 严重低压与紧急低压分界 |
| `COM_LOW_BAT_ACT` | 使用飞控实际参数值和原生枚举 | 参数 Fact 的枚举定义 | 飞控低电量处置动作 |

**参数写入路径。** `FactPanelController` 在当前车辆参数就绪后取得上述 Fact；切换活动车辆时重新创建 controller。四个参数都存在时显示配置组，编辑经原生 ParameterManager 写入飞控。`CustomFirmwarePlugin::_getMetaDataForFact()` 补充三个电压参数的元数据；元数据默认值与飞控已经保存的参数值分别管理。

**燃料电池状态标记。** 电源图标右上角另有 FCS 状态圆点：遥测新鲜且连接状态为 Disconnected，或有效设备状态为 9～12 时显示红色；状态 13（输出限流）显示橙色；其余状态不显示该告警圆点。圆点与电池电压档位使用不同输入。

#### 3.9.3 Fuel 遥测、单位与母线告警

**Fuel 字段映射。** 原生 `VehicleFuelStatusFactGroup` 以 **1000 ms** FactGroup 更新周期组织 `FUEL_STATUS`（ID 371）数据。`telemetryAvailable` 使顶部 Fuel 入口可见；详情使用相同 Vehicle Fact。

| 消息字段 → Fact | 界面格式与有效性 | 单位约定 |
|---|---|---|
| `percent_remaining → percentRemaining` | `UINT8_MAX` 映射为 NaN；其余值四舍五入显示百分比 | % |
| `remaining_fuel → remainingFuel` | 有限值时同时显示于顶部第二行和详情，1 位小数 | 当前界面按 `fuel_type=1` 附 ml、`fuel_type=2` 附 MPa；数值直接显示，无比例换算 |
| `maximum_fuel → maximumFuel` | 有值时在详情显示容量，1 位小数 | 原值显示；`fuel_type=1` 附 ml、`fuel_type=2` 附 MPa |
| `consumed_fuel → consumedFuel` | NaN 保持未知，详情仅显示有效值，1 位小数 | 原值显示；`fuel_type=1` 附 ml、`fuel_type=2` 附 MPa |
| `flow_rate → flowRate` | 原值写入 Fact，2 位小数 | 当前详情页只显示数值，无单位后缀 |
| `temperature → temperature` | 原值写入 Fact，1 位小数 | K |
| `id → fuelId`、`fuel_type → fuelType` | 保存设备编号与类型，类型用于界面数量单位 | 未知类型的数量字段不追加单位 |

| Fuel 百分比区间 | 图标／数值颜色 | 例子 |
|---|---|---|
| `p > 50%` | 绿 | 51% |
| `25% < p ≤ 50%` | 橙 | 50%、26% |
| `p ≤ 25%` | 红 | 25%、0% |
| NaN | 主题文字色，显示 `n/a` | 消息中的百分比为未知值 |

**发电机母线输入。** 原生 `VehicleGeneratorFactGroup` 解析 `GENERATOR_STATUS`（ID 373），`generator.busVoltage` 直接对应 `bus_voltage`，FactGroup 更新周期为 **1000 ms**。告警阈值 `COM_GEN_V_LOW`（V）和确认时间 `COM_GEN_LOW_T`（s）读取飞控参数；custom 使用这两个参数的实际值。

| 当前状态与输入 | 持续时间要求 | 状态转换 |
|---|---|---|
| 正常，`V < COM_GEN_V_LOW` | 连续达到 `COM_GEN_LOW_T` 秒 | 进入母线低压告警 |
| 告警，`V > COM_GEN_V_LOW` | `V` 持续大于 `COM_GEN_V_LOW`，达到 `COM_GEN_LOW_T` 秒 | 解除母线低压告警 |
| 电压恰好等于阈值 | 不累计 | 取消待确认计时，保留已确认状态 |
| 待确认期间回到原区间 | 条件中断 | 取消本轮计时；下一次条件成立重新计时 |
| 确认时间为 0 | 即时 | 条件成立即切换状态 |
| 阈值或确认时间变化 | 重新评估 | 取消旧计时，使用新的参数 |
| 电压／参数非有限数、确认时间小于 0 或车辆失联 | 有效条件不足 | 取消待确认并隐藏提示；恢复后按保留状态评估 |
| 切换车辆 | 新设备会话 | 清空已确认状态和计时 |

`_updateWarningState()` 在转换方向首次出现时启动单次定时器；同方向连续遥测保留原计时起点。`_completePendingTransition()` 到期后复核条件，显示条件为 `_warningActive && _telemetryValid`。页面显示一位小数的当前母线电压。此提示使用原生 Fact 与车辆通信状态判定有效性。

#### 3.9.4 燃料电池控制器 FCS 的遥测与控制

**页面与数据通路。** 工具栏 `PowerSystemIndicator` 打开 `PowerSystemIndicatorPage`。燃料控制由 `corePlugin.fuelCellController` 提供；控制器绑定当前活动 Vehicle，从飞控接收 `FUEL_CELL_STATUS`（ID 61001），并沿该 Vehicle 的主 MAVLink 2 链路发送 `FUEL_CELL_CONTROL`（ID 61000）。机载电脑扩展遥测单独经 14602 获取，见本节后文。

**一次启动请求怎样完成。** 用户点击启动后，控制器先为本次操作分配 `request_id`，把“启动”及目标飞控身份放入 ID61000 发送。随后 ID61001 回传相同的 `response_request_id` 和处理结果时，界面才把这次请求标为已接受或失败。请求被接受后，设备的启动进度继续由 `device_state` 更新，例如进入启动阶段，再进入运行阶段。界面分别呈现“这次请求的结果”和“设备目前的工作阶段”：前者结束按钮的等待状态，后者说明设备实际运行到哪一步。

<a href="docs/assets/custom-development/diagrams/18-fuel-cell-control.svg"><img src="docs/assets/custom-development/diagrams/18-fuel-cell-control.svg" alt="燃料电池控制请求与状态回传" width="50%" /></a>

| 报文／字段 | 编码与换算 | QGC 使用方式 |
|---|---|---|
| `FUEL_CELL_CONTROL`（ID 61000） | `request_id:uint32`、target system/component、`control_command:uint8`、`reset_fault:uint8` | 每次新操作生成非零请求 ID；重发保持同 ID 和控制字段 |
| `FUEL_CELL_STATUS`（ID 61001） | 来源 SYSID／COMPID 必须匹配当前 Vehicle | 同时提供设备数据、连接状态和控制结果 |
| `response_request_id`、`control_result` | 与本地 pending 的 `request_id` 匹配；结果 `MAV_RESULT_ACCEPTED` 表示飞控接纳 | 更新请求状态 `Accepted`；设备运行阶段继续由 `device_state` 报告 |
| `requested_power` | `uint16`，范围 `[0,65535] W`，0 位小数 | 状态新鲜时显示需求功率 |
| `soc` | `uint16`，每计数表示 0.01 个百分点；显示 `raw/100`，单位 %，2 位小数 | 编码 `[0,65535]` 对应 `[0,655.35]%`；设备连接有效时显示，界面不另钳位到 100% |
| `dcdc_output_current` | `uint16`，显示 `raw/100 A`，对应 `[0,655.35] A`，2 位小数 | 设备连接有效时显示 DCDC 输出电流，65535 也是有效编码 |
| `control_command` | 0=Off、1=On、2=Emergency Stop | 显示当前飞控保持的控制命令 |
| `connection_state` | 0=从未连接、1=连接正常、2=曾连接后断开；QGC 本地 Unknown=-1 | 有效状态达到 1000 ms 未更新或 Vehicle 失联时显示 Unknown |

**控制动作和提交条件。** 普通操作要求状态新鲜、`connection_state=1`、当前主链路连接且使用 MAVLink 2、没有待确认请求或复位冷却。页面打开确认框时保存 `sessionRevision`，提交时核对同一 Vehicle 会话。

| 控件／方法 | `control_command` | `reset_fault` | 交互与调度 |
|---|---:|---:|---|
| 开机 `requestStartFcs()` | 1 | 0 | 点击后直接提交 |
| 停机 `requestStopFcs()` | 0 | 0 | 确认对话框后提交 |
| 紧急停机 `requestEmergencyStopFcs()` | 2 | 0 | 确认后以新请求 ID 替换普通 pending，可在复位冷却期间提交；同一紧停 pending 期间不重复提交 |
| 故障复位 `requestFaultReset()` | 0 | 1 | 确认后提交；成功回执后进入 400 ms 本地冷却 |

| 事务参数 | 实现值 | 状态变化 |
|---|---|---|
| 状态检查周期 | 100 ms | 更新 freshness、按钮使能和事务截止时间 |
| 状态有效期 | `<1000 ms` | 达到 1000 ms 后状态 Unknown，pending 进入 `Unconfirmed` |
| 请求重发间隔 | 500 ms | 同一请求最多发送 3 次，包含首次 |
| 请求总时限 | 2000 ms | 未收到匹配成功／失败结果时进入 `Unconfirmed` |
| 成功 | 匹配 ID 且 `control_result=0` | `Pending → Accepted` |
| 拒绝／失败 | 临时拒绝、拒绝、未支持或其他结果 | `Pending → Failed`，保存结果文本 |
| 设备／链路失效 | pending 时无有效状态或控制链路 | `Pending → Unconfirmed` |

**FCS 状态码。** 接收层接受 `device_state` 的 `[0,15]`；页面与监测模型解释以下已定义值，14／15 按未知状态处理。

| 值 | 状态 | 值 | 状态 |
|---:|---|---:|---|
| 0 | 上电中 | 7 | 停机中 |
| 1 | 上电完成 | 8 | 停机完成 |
| 2 | 进入待机 | 9 | 进入故障停机 |
| 3 | 待机 | 10 | 故障停机完成 |
| 4 | 启动中 | 11 | 进入紧急停机 |
| 5 | 启动完成 | 12 | 紧急停机完成 |
| 6 | 运行中 | 13 | 输出电流受限 |

#### 3.9.5 燃料电池事件与状态快照监测

**快照和事件分别说明什么。** 状态快照回答“设备现在处于什么状态”，EVENT（ID 410）事件回答“刚才发生了什么变化”。QGC 先使用当前监测会话的快照建立状态基准，再按事件顺序更新告警；同一次故障过程通过 `episode` 编号关联。这样，进入页面时可以直接看到已有故障，运行期间也能收到新故障和恢复变化。用户关闭提示后，程序保留这个故障过程的已通知记录，后续数据继续更新设备状态。

**快照和事件双输入。** `FuelCellMonitorManager` 绑定活动 PX4 Vehicle：`FUEL_CELL_MONITOR_STATUS`（ID 61003）建立当前监测快照，原生事件流 `EVENT`（ID 410）经 `Vehicle::fuelCellEventReceived` 提供状态转换。`MainWindow::syncFuelCellAlerts()` 将 `corePlugin.fuelCellMonitor.alerts` 同步至 `criticalVehicleMessagePopup.fuelAlerts`。Vehicle 的事件入口将转换文本写入状态消息列表；监测模型负责当前异常快照提示、监测流状态消息与选定类别的语音。

| 输入字段 | 具体用途 |
|---|---|
| `monitor_session_id:uint64` | 非零监测会话身份；切换会话后重新建立基准，保存最近 8 个已结束会话 ID |
| `time_boot_ms:uint32`、`transition_seq:uint32` | 时间差按 32 位回绕计算；时间倒退、序号减小或时间与序号均相同的快照不接纳；接纳的新快照更新 1000 ms 时效 |
| `link_episode_id`、`device_episode_id` | 标识持续中的链路／设备异常过程；0 表示该域没有活动异常 |
| `connection_state`、`device_state` | 当前 CAN 连接状态和 FCS 状态；与对应异常 episode 一起校验 |
| 首次快照 `transition_seq` | 作为事件接收水位，之后接受序号大于水位的事件；事件先到时暂存最多 64 项 |

**快照与事件字段校验。** 快照要求 `connection_state∈[0,2]`、`device_state∈[0,15]`、两个 episode ID 均不大于 `transition_seq`；链路断开状态 2 与非零 `link_episode_id` 对应。连接正常且设备状态为已定义的 0～13 时，状态 9～13 对应非零设备 episode，0～8 对应零设备 episode。EVENT（ID 410）要求非零 session 与 sequence，episode 不大于 sequence；链路域前态为 0～2、当前态为 1～2、flags 为 0，设备域按下表的未知状态位校验。后续快照更新状态，但只有首次快照建立事件水位；收到的后续事件逐项推进水位。

**EVENT（ID 410）参数布局。** `FuelCellMonitorProtocol::decode()` 使用小端字节序解析 `arguments`。消息内的 `event.id` 字段区分业务事件：链路事件编号为 `0x01F1E47B`，设备事件编号为 `0x01C7E8D1`。

| 参数字节偏移 | 类型／字段 | 含义 |
|---:|---|---|
| 0～7 | `uint64 session` | 监测会话 ID |
| 8～11 | `uint32 sequence` | 转换序号 |
| 12～15 | `uint32 previousEpisode` | 上一异常过程 ID |
| 16～19 | `uint32 episode` | 当前异常过程 ID |
| 20 | `uint8 previousState` | 上一状态，设备未知前态可为 255 |
| 21 | `uint8 state` | 当前状态 |
| 22 | `uint8 flags` | 设备域 bit0 对应未知前态，bit1 对应当前状态 14／15；链路域为 0 |

| 告警分类 | 条件／严重度 | 展示和播报 |
|---|---|---|
| CAN 通信断开 | link state=2；`MAV_SEVERITY_ERROR` | 保留活动 episode，语音播报 |
| 故障停机 | device state=9／10；ERROR | 显示阶段名称，语音播报 |
| 紧急停机 | device state=11／12；CRITICAL | 显示阶段名称，语音播报 |
| 电流受限 | device state=13；WARNING | 更新提示 |
| 状态待确认 | 设备状态未知、快照过期或连接无效 | 已有异常过程附加“状态待确认”，保留原告警严重度；仅未知异常类别 `Unconfirmed` 使用 WARNING |
| 监测流中断 | 100 ms 周期检查；快照间隔达到 1000 ms | 显示监测数据未更新；新快照到达时标记恢复 |
| 相邻重复提示 | 最近一次提示类别相同且间隔 `<5000 ms` | 合并展示和语音；已知异常类别转换可立即提示；按 episode 记录，已通知集合最多保留 512 项 |

**恢复和关闭提示。** 快照及事件继续更新异常过程：已退出的过程显示“已恢复／已退出该状态”。`dismissAlerts()` 清空当前提示列表并保留 episode 通知记录，同一已通知过程继续去重；Vehicle 切换重新初始化监测会话。该模块在在线 PX4 主链路运行，回放链路不生成实时监测提示。

#### 3.9.6 机载电脑扩展燃料遥测

**独立 UDP 采样。** `PowerSystemIndicator.qml` 创建 `FuelCellTelemetry`，将活动 Vehicle 的 SYSID 及 `FuelCellTelemetrySettings` 两个 Fact 绑定到该对象。启用 SYSID 后立即查询，再每 500 ms 向 `192.168.144.110:14602` 发送 ASCII 查询请求 `GET FUEL_CELL_TELEMETRY/1`，获取 `FUEL_CELL_TELEMETRY`（ID 61002）遥测，本地绑定系统分配端口。

| 参数／接收条件 | 当前实现 |
|---|---|
| `boxAddress` | 默认 `192.168.144.110`；保存前要求规范 IPv4 单播地址 |
| `boxPort` | uint16，默认 14602，范围 `[1,65535]` |
| UDP 来源 | 独立 socket 要求匹配设置的 IP 与端口，单数据报不超过 `MAVLINK_MAX_PACKET_LEN`，MAVLink CRC 校验通过；原生入口接收 `MAVLinkProtocol` 已解析消息 |
| MAVLink 消息 | `FUEL_CELL_TELEMETRY`（ID 61002）；同时监听原生 `MAVLinkProtocol::messageReceived` 入口 |
| 报文来源身份 | 来源 SYSID 等于活动 Vehicle，COMPID 为 `MAV_COMP_ID_ONBOARD_COMPUTER=191`，`sample.id=0` |
| 去重和失效 | 与上一接纳样本相同的 `time_boot_ms` 不重复接纳；时间戳变化的样本刷新 2000 ms 有效期，到期清空数值；当前实现按时间戳相等去重 |
| 字段有效性 | 对应 `valid_flags` 位为 1，数值为 finite 时发布到 `values`；地址、端口或 SYSID 改变时清空并重启采样 |

**页面字段映射。** 扩展遥测区域显示下表字段；DCDC 输出电流和 FCS 系统状态由 ID61001 提供，各扩展遥测字段按有效位独立显示。

| 页面字段／QVariantMap 键 | MAVLink 字段／有效位 | 转换与显示单位 |
|---|---|---|
| 入口温度 `inletTemperature` | `inlet_temperature`／bit1 | 原值，1 位小数，°C |
| 出口温度 `outletTemperature` | `outlet_temperature`／bit2 | 原值，1 位小数，°C |
| 风机占空比 `fanDuty` | `fan_duty`／bit3 | 原值，2 位小数，% |
| 入口压力 `inletPressure` | `inlet_pressure`／bit5 | 原值，2 位小数，kPa |
| 电堆电压 `stackVoltage` | `stack_voltage`／bit7 | 原值，2 位小数，V |
| 电堆电流 `stackCurrent` | `stack_current`／bit8 | 原值，2 位小数，A |
| DCDC 状态 `dcdcState` | `dcdc_state`／bit11 | 原始整数状态码 |
| DCDC 故障 `dcdcFault` | `dcdc_fault`／bit12 | 原始整数故障码 |
| DCDC 温度 `dcdcTemperature` | `dcdc_temperature_raw`／bit13 | `raw − 40`，整数 °C |
| 系统子状态 `systemSubstate` | `system_substate`／bit15 | uint16 状态码；扩展字段位于 MAVLink payload 偏移 48／49，小端解码 |

**编码范围与界面单位。** 温度、风机占空比、入口压力、电堆电压和电流均为 float，接收层使用有效位和 `isfinite()` 判定，不追加数值钳位；其中协议的风机占空比单位为 0～100%，界面直接显示百分数。DCDC 状态、故障、原始温度均为 uint8，编码范围 0～255，温度偏移后为 −40～215，页面单位为 °C；系统子状态为 uint16，范围 0～65535。报文字段未定义的状态名称按原始代码显示。

#### 3.9.7 电源显示与告警代码入口

| 功能 | 源码定位 | 关键职责 |
|---|---|---|
| 顶部电源入口 | [PowerSystemIndicator.qml](custom/src/UI/toolbar/PowerSystemIndicator.qml) | 首块电池绑定、功率、档位、FCS 标记和直连遥测对象 |
| 电源详情 | [PowerSystemIndicatorPage.qml](custom/src/QmlControls/PowerSystemIndicatorPage.qml) | 电池参数、设备控制及测量详情 |
| FCS 控制 | [FuelCellControllerManager.cc](custom/src/FuelCellController/FuelCellControllerManager.cc) | ID61000／61001、控制事务、请求结果和量纲转换 |
| FCS 状态监测 | [FuelCellMonitorManager.cc](custom/src/FuelCellMonitor/FuelCellMonitorManager.cc) | 状态快照、事件顺序和告警过程 |
| FCS 事件字段 | [FuelCellMonitorProtocol.h](custom/src/FuelCellMonitor/FuelCellMonitorProtocol.h) | EVENT（ID 410）的 `event.id`、参数偏移、字节序及快照契约 |
| 机载电脑扩展遥测 | [FuelCellTelemetry.cc](custom/src/FuelCellTelemetry/FuelCellTelemetry.cc) | UDP 请求、ID61002 有效位、时间判定及单位转换 |
| 原生事件转发 | [Vehicle.cc](src/Vehicle/Vehicle.cc) | EventHandler 接线发送 `fuelCellEventReceived`；`addFuelCellMessage()` 将文本写入 `StatusTextHandler` |
| 原生告警弹窗 | [MainWindow.qml](src/UI/MainWindow.qml) | `syncFuelCellAlerts()` 连接监测模型，关闭时调用 `dismissAlerts()` |
| 产品入口与参数元数据 | [CustomFirmwarePlugin.cc](custom/src/FirmwarePlugin/CustomFirmwarePlugin.cc) | 替换 Battery、插入 Fuel、补充 UAVCAN 电压 Fact 元数据 |
| Fuel 概览与详情 | [FuelStatusIndicator.qml](custom/src/UI/toolbar/FuelStatusIndicator.qml)、[FuelStatusIndicatorPage.qml](custom/src/QmlControls/FuelStatusIndicatorPage.qml) | 百分比区间、剩余数量、单位与字段可见性 |
| 母线告警 | [GeneratorBusVoltageAlert.qml](custom/src/FlightDisplay/GeneratorBusVoltageAlert.qml) | 持续时间确认、恢复和车辆切换 |
| 原生燃料遥测 | [VehicleFuelStatusFactGroup.cc](src/Vehicle/FactGroups/VehicleFuelStatusFactGroup.cc) | ID371 解码、未知值转换与 Fact 发布 |
| 原生发电机遥测 | [VehicleGeneratorFactGroup.cc](src/Vehicle/FactGroups/VehicleGeneratorFactGroup.cc) | ID373 解码、母线及其他发电机测量 |

---

<a id="radar"></a>

### 3.10 Proximity Radar 十方向距离提示

#### 3.10.1 数据链路与功能入口

**距离遥测覆盖层。** `CustomFirmwarePlugin::toolIndicators()` 将雷达图标插入 GPS 指示器之后。`ProximityRadarIndicator` 从活动 Vehicle 的 `distanceSensors` 读取十方向距离；任一方向具有有限数值时显示入口，点击打开 `ProximityRadarIndicatorPage`。

**一次距离消息如何变成提示。** 飞控发送 `DISTANCE_SENSOR`（ID 132）时，报文携带测距值和传感器方向。原生 FactGroup 先把厘米换算为米，再按方向放到“前、前右、右”等对应 Fact 中；Fact 可以理解为同时携带数值、单位和变化通知的数据对象。例如前方收到 340 cm、右侧收到 720 cm，界面分别得到 3.4 m 和 7.2 m。默认提示距离为 5 m，此时前方行显示红色，右侧行正常，顶部雷达图标因至少一个方向进入提示范围而红色闪烁。点击图标即可看到是哪些方向触发了提示。

**修改阈值怎样同步到概览和详情。** 顶部图标和详情页读取同一个方向模型与同一个阈值 Fact，详情中的数值编辑完成后，两处会立即按新阈值重新判断。沿用上例，将阈值改为 3 m 后，3.4 m 的前方距离退出提示范围；其他方向也在同一次设置变化后重新计算。每个方向独立比较，顶部只汇总是否存在任一告警方向，因此多方向接近时详情能保留各自结果。该阈值保存为 QGC 本地设置，作用是调整界面提示距离；飞控的避障动作由飞控参数和控制逻辑执行。

<a href="docs/assets/custom-development/diagrams/19-proximity-radar.svg"><img src="docs/assets/custom-development/diagrams/19-proximity-radar.svg" alt="十方向距离测量与接近告警" width="50%" /></a>

**原生接收与单位换算。** `VehicleDistanceSensorFactGroup::handleMessage()` 解码 `DISTANCE_SENSOR`（ID 132），按 `orientation` 写入方向 Fact。`current_distance/min_distance/max_distance` 均为 uint16、单位 cm，原值除以 100.0 转为 m；编码 `[0,65535]` 对应 `[0,655.35] m`，界面显示 2 位小数。接收层不按 min/max 裁剪当前距离。FactGroup 的 **250 ms** 是界面值通知的更新周期，报文到达时间由飞控发送周期决定。

#### 3.10.2 十方向与协议取值对应

| 界面方向 | `MAV_SENSOR_ORIENTATION` | 原生 Fact | 具体方位 |
|---|---|---|---|
| 前 | `MAV_SENSOR_ROTATION_NONE=0` | `rotationNone` | 机体正前 |
| 前右 | `MAV_SENSOR_ROTATION_YAW_45=1` | `rotationYaw45` | 前右 45° |
| 右 | `MAV_SENSOR_ROTATION_YAW_90=2` | `rotationYaw90` | 正右 90° |
| 后右 | `MAV_SENSOR_ROTATION_YAW_135=3` | `rotationYaw135` | 后右 135° |
| 后 | `MAV_SENSOR_ROTATION_YAW_180=4` | `rotationYaw180` | 正后 180° |
| 后左 | `MAV_SENSOR_ROTATION_YAW_225=5` | `rotationYaw225` | 后左 225° |
| 左 | `MAV_SENSOR_ROTATION_YAW_270=6` | `rotationYaw270` | 正左 270° |
| 前左 | `MAV_SENSOR_ROTATION_YAW_315=7` | `rotationYaw315` | 前左 315° |
| 上 | `MAV_SENSOR_ROTATION_PITCH_90=24` | `rotationPitch90` | 机体上方 |
| 下 | `MAV_SENSOR_ROTATION_PITCH_270=25` | `rotationPitch270` | 机体下方 |

**共享模型。** `radarModel.entries` 保存 `fact` 与方向名称；`factAvailable()` 用 `isFinite(Number(fact.rawValue))` 判断有效，详情通过 `radarData` 接收同一模型。因此概览和详情使用相同方向、数值、阈值和告警结果。

#### 3.10.3 告警参数、比较条件与动画

| 参数 | 类型／默认值 | 范围、单位及持久化 | 生效方式 |
|---|---|---|---|
| `proximityRadarAlertDistance` | double／5.0 | 0.1～100.0 m，1 位小数；`FlyView/proximityRadarAlertDistance` | 详情中的 `LabelledFactTextField` 编辑，同一 Fact 即时更新所有方向 |
| 设置对象 | `corePlugin.flyViewCustomSettings` | Fact 不可用或不是有限数时读取 5.0 m | 本地显示参数 |
| 闪烁时间 | 400 ms + 400 ms | 一次渐隐与渐显周期共 800 ms | 告警期间无限循环 |
| 透明度 | 1.0 → 0.25 → 1.0 | 图标 opacity | 告警结束恢复 1.0 |

| 判定条件 | 顶部行为 | 详情行为 |
|---|---|---|
| 任一有效距离 `d < 阈值` | 聚合图标红色闪烁 | 对应方向标红 |
| `d == 阈值` 或 `d > 阈值` | 该方向不贡献告警 | 正常显示该方向距离 |
| 多方向同时小于阈值 | 一个聚合告警入口 | 各方向分别保留告警结果 |
| 某方向不是有限数 | 不计入该方向判断 | 隐藏该方向行 |
| 所有方向均无有效值 | 隐藏顶部入口 | 无可展示距离 |

**数据有效性与参数归属。** 各方向保存最后收到的距离，QML 对当前有限值进行阈值比较；本模块没有独立的样本超时清理。切换活动 Vehicle 后绑定新车辆的距离 Fact。告警距离保存在本地设置组，只控制 QGC 的接近提示；飞控的避障参数和动作由飞控自身配置决定。

#### 3.10.4 代码入口

| 功能 | 源码定位 | 关键实现 |
|---|---|---|
| 注册工具条入口 | [CustomFirmwarePlugin.cc](custom/src/FirmwarePlugin/CustomFirmwarePlugin.cc) | `toolIndicators()` 将雷达插入 GPS 后 |
| 数据与聚合告警 | [ProximityRadarIndicator.qml](custom/src/UI/toolbar/ProximityRadarIndicator.qml) | `entries`、`factAvailable()`、`factInAlert()`、动画 |
| 详情与阈值编辑 | [ProximityRadarIndicatorPage.qml](custom/src/QmlControls/ProximityRadarIndicatorPage.qml) | `radarData` 模型与 Fact 控件 |
| 参数元数据 | [FlyViewCustom.SettingsGroup.json](custom/src/Settings/FlyViewCustom.SettingsGroup.json) | 默认 5 m、0.1～100 m、1 位小数 |
| MAVLink 到 Fact | [VehicleDistanceSensorFactGroup.cc](src/Vehicle/FactGroups/VehicleDistanceSensorFactGroup.cc) | ID132、方向匹配与 cm→m 换算 |

---

<a id="comms"></a>

### 3.11 通信链路、4G 遥控、初始化资源与 Android USB

#### 3.11.1 通信模块职责与端点

**链路与业务分层。** `LinkManager` 管理飞控传输连接，`MAVLinkProtocol` 完成外层帧处理，`Vehicle` 持有飞控状态；`FlyViewLinkController` 管理 local／4G 方案、目标身份和第一路视频地址。Rouke 独立控制 socket、A8 SDK 和燃料电池遥测 socket 的配置由各自模块管理。

| 连接方案 | 飞控 UDP 远端 | QGC 本地绑定 | 第一路 RTSP 地址 | 遥控 SDK 转发 |
|---|---|---|---|---|
| local | `192.168.144.125:14550` | `0.0.0.0:14550` | `rtsp://192.168.144.25:8554/main.264` | 停止 ID70 周期输出；停止 CH15 模式请求 |
| 4G，内部值 `cellular` | `119.45.168.211:62154` | 端口 `0`，由操作系统分配源端口 | `rtsp://119.45.168.211:52154/main.264` | 链路、飞控身份与 SDK 输入就绪后启用 |

**首次部署的默认配置。** `DefaultCommunicationLinkInstaller::ensureInstalled()` 在 LinkManager 读取持久化连接前执行。`LinkConfiguration::settingsRoot()/count` 为 0 时写入 `Link0`：名称 `local`、类型 UDP、本地端口 14550、一个目标 `192.168.144.125:14550`、`auto=false`、`high_latency=false`，随后将 `count` 写为 1。已有连接配置继续按原值加载。原生 `autoConnectUDP` 的产品默认值为 false。

#### 3.11.2 方案切换、固定对端与视频地址同步

**页面入口。** 飞行视图右侧设置图标直接打开 `FlyViewLinkSettings.qml`。左侧竖向导航提供“通信”和“视频”：通信页切换方案并自动连接，视频页编辑两路 URL。相机控制栏与链路设置弹层共享页面边界，并互斥展开。

<a href="docs/assets/custom-development/diagrams/20-communication-profile.svg"><img src="docs/assets/custom-development/diagrams/20-communication-profile.svg" alt="通信方案自动切换与连接建立" width="50%" /></a>

**从 local 切换到 4G 的执行过程。** 用户点击 4G 后，控制器先通知遥控转发模块释放旧路由中的 RC override，再关闭匹配当前方案的连接；确认旧连接已从 LinkManager 移除后，将 `videoSettings.rtspUrl` 写为 `rtsp://119.45.168.211:52154/main.264`，并创建面向 `119.45.168.211:62154` 的 UDP 连接。新连接收到有效飞控心跳并与对应 Vehicle 建立身份关联后，前台应用中的新鲜 SDK 通道数据开始按 4G 路由转发。

视频播放器和“应用设置 → 视频”读取同一个第一路 RTSP Fact，方案切换后两处同步更新。切回 local 时，转发模块释放并停止 ID70，将第一路 URL 恢复为 `rtsp://192.168.144.25:8554/main.264`，控制器以本地端口 `14550` 自动连接 `192.168.144.125:14550`。

第二路继续使用 `secondaryRtspUrl`，默认 `rtsp://192.168.144.100:8554/live`。A8 SDK 控制使用 `sdkHost/sdkPort`，默认 `192.168.144.25:37260`；Rouke 53022 控制使用 `roukeUdpHost/roukeUdpPort`，默认 `192.168.144.110:8888`。链路方案切换只修改飞控连接和第一路视频地址。

| 阶段／条件 | 程序处理 | 数值与状态 |
|---|---|---|
| `selectProfile()` | 发布 `overrideRouteAboutToChange`；串行断开匹配 local／4G 端点的旧连接，再创建新连接 | `Phase`：`Idle → Closing → Connecting → Idle` |
| 旧连接关闭 | 等待 LinkManager 的连接列表移除旧连接 | 上限 5000 ms；超过后显示可重试状态 |
| UDP 已打开 | 等待该链路的有效飞控心跳 | 初次等待 15000 ms；结束界面等待后 socket 仍接收后续心跳 |
| 身份建立 | 心跳 `sysid>0`、`compid=MAV_COMP_ID_AUTOPILOT1`，类型为非 GCS、autopilot 有效 | 同一所选链路只建立一个目标身份；多身份进入路由冲突状态 |
| 持续在线 | `_stateTimer` 每 250 ms 检查心跳时间 | 心跳间隔达到 4000 ms，清除遥控路由并显示失联 |
| 4G 控制就绪 | 活动 Vehicle 的 SYSID／默认 COMPID 匹配，且 VehicleLinkManager 包含该链路 | `cellularControlReady=true`；配置须有 `customFixedPeer=true` |
| 重复选择当前已连接方案 | 复用连接并重新应用对应视频配置 | 第一 URL 回到该方案的预置地址 |
| 自动 UDP 监听冲突 | 临时关闭与 local 端口相同的默认自动监听 | 恢复标记保存在 `CustomFlyViewLink/restoreAutoConnectUDP`，退出或下次启动恢复 |

**UDP 收发目标。** `custom/src/Comms/UDPLink.cc` 复用原生 `UDPLink.h`、工作线程和收发接口。4G 的 `customFixedPeer=true` 将收发对端固定为 `119.45.168.211:62154`。

local／普通 UDP 收到非空数据报后，将来源 IP 和端口加入本次连接的 `_sessionTargets`；后续发送覆盖配置目标与已学习的会话目标，并按 IP、端口去重。绑定失败会发出断开完成通知，供 LinkManager 释放连接对象。

**两处设置共享同一 Fact。** URL 编辑在回车、结束编辑、切页或关闭时提交；未编辑字段随 Fact 更新，编辑草稿在提交前独立保存。

| 视频配置 | 共享对象与持久化键 | 消费者 | 方案切换行为 |
|---|---|---|---|
| RTSP 地址 1 | `settingsManager.videoSettings.rtspUrl`，原生 `Video` 分组 | 原生 `VideoManager` | local 写入 `rtsp://192.168.144.25:8554/main.264`；4G 写入 `rtsp://119.45.168.211:52154/main.264`；同时选择 RTSP 来源并启用视频 |
| RTSP 地址 2 | `corePlugin.videoCustomSettings.secondaryRtspUrl`，`Video/secondaryRtspUrl` | `DualVideoManager` | 保持用户配置；空字符串表示停用第二路 |

#### 3.11.3 4G 的 RC_CHANNELS_OVERRIDE（ID 70）编码与发送

**SDK 数据输入。** `UniRcChannelController` 对每帧有效 `0x42` 数据发布 `rawChannelsReceived`，即使数值相同也刷新输入时间。`UniRcOverrideController` 使用这 16 路原始值，保留通道顺序；各云台动作仍由 [3.7 UniRC 通道映射](#unirc)所列策略独立处理。

| 项目 | 实现值／条件 | 执行位置 |
|---|---|---|
| 输入帧 | 必须恰好 16 路；每路为整数且在 `[900,2100]` | `updateChannels()`、`UniRcOverridePolicy::update()` |
| 转发就绪 | 所选 4G 路由有效、应用前台、目标身份已确认、新 SDK 样本有效 | `setRoute()`、`_applicationStateChanged()` |
| 输出频率 | 周期 50 ms，即最高 20 Hz；相同 PWM 的持续 SDK 帧也维持输出 | `QTimer(Qt::PreciseTimer)`、`poll()` |
| 输入失鲜 | 当前时刻减最后样本时刻 `>=350 ms` | 发送一次释放帧，停止后续周期输出 |
| MAVLink 消息 | MAVLink 2 `RC_CHANNELS_OVERRIDE`（ID 70） | 按当前链路的序号／签名状态 `encode_chan()` |
| 地址字段 | sender 使用 QGC system/component；target 使用已识别飞控 system/component | 不使用固定的飞控 SYSID |
| 正常 CH1～CH16 | `chan1_raw`～`chan16_raw` 写入 SDK 原值 | 不在转发层缩放或调整方向 |
| CH17、CH18 | `65535`（忽略） | 正常发送与释放均保持忽略 |
| 释放 CH1～CH8 | `0` | MAVLink 的释放语义 |
| 释放 CH9～CH16 | `65534` | MAVLink 扩展通道的释放语义 |

**会话结束。** 切回 local、目标变化、SDK 无效／失鲜、输入接口关闭、应用后台及退出都会清除样本。路由变更时先在旧链路排入释放帧，再关闭连接；恢复前台或新路由后等待新 SDK 帧。飞控对 ID70 的输入选择、通道功能及输入失联动作由飞控固件参数决定。

<a id="cellular-ch15"></a>

#### 3.11.4 CH15 的 Hold／Return 双挡切换

**功能与输入来源。** CH15 是保持挡位的按钮，实机输出为 `1700` 和 `1200`：按下一次从 `1700` 变为 `1200`，再次按下从 `1200` 回到 `1700`。程序读取 SDK 16 通道数组的下标 `14`，以 `1500` 为分界：从高挡切到低挡请求 Return（返航），从低挡切到高挡请求 Hold（悬停）。该功能绑定飞行视图中选择的 4G 通信方案，模式请求发送到 `119.45.168.211:62154` 对应的飞控连接。

**启用条件与调用链。** Android 遥控器的 `UniRcChannelController` 收到 SDK 通道帧后，发布 `rawChannelsReceived`；`UniRcOverrideController` 先校验整帧并处理 ID70 转发，再把 CH15 交给 `UniRcFlightModePolicy` 判断挡位变化。产生模式事件时，`FlyViewLinkController::requestFlightMode()` 重新检查当前路由并发送飞控模式请求。以下条件共同决定一次按钮操作能否进入发送阶段。

| 检查对象 | 具体条件 | 程序中的作用 |
|---|---|---|
| 通信方案与连接 | `selectedProfile=cellular`；链路已连接、当前未切换链路，UDP 配置为 `customFixedPeer=true` | 使用 `119.45.168.211:62154` 的所选 4G 链路 |
| 飞控身份 | 已从所选链路识别非零 SYSID 和 `MAV_COMP_ID_AUTOPILOT1`；活动 Vehicle 的 SYSID、默认 COMPID 与识别结果一致，且 Vehicle 包含该链路 | 确定模式请求所属飞控；SYSID 从实际心跳获取 |
| 飞控在线状态 | 最近一次有效飞控心跳距当前时间小于 `4000 ms`；同一所选链路的飞控身份唯一 | 维持 `cellularControlReady`；发送模式请求前再次检查 |
| SDK 输入 | 恰好 16 个整数，每一路均在闭区间 `[900,2100]`；输入间隔小于 `350 ms` | 整帧通过校验后更新遥控输入，并提取 CH15 |
| 应用与转发状态 | QGC 位于前台；当前 4G 路由已经建立，正常 ID70 帧已排入链路写出流程，`forwarding=true` | 开始记录 CH15 基准并识别后续变挡 |
| 固件与编码能力 | 活动 Vehicle 为 `MAV_AUTOPILOT_PX4`；PX4 插件能够为 Hold 或 Return 返回模式编码 | 生成 `SET_MODE`（ID 11）的 `base_mode` 和 `custom_mode` |

<a href="docs/assets/custom-development/diagrams/21-ch15-hold-return.svg"><img src="docs/assets/custom-development/diagrams/21-ch15-hold-return.svg" alt="CH15 挡位检测与飞行模式切换" width="50%" /></a>

**量程、触发区间与首次基准。** `1200/1700` 是当前按钮的两个实测挡位；`[900,2100]` 是程序接受的通道范围，`1500` 是模式判断阈值。首次切到 4G、重新建立控制路由或恢复有效输入时，程序先记住按钮停留的位置。第一个有效非中界值只建立基准，后续从一个区间进入另一个区间才触发模式请求。值恰好为 `1500` 时保留已经记录的挡位；尚未建立基准时，继续等待第一个小于或大于 `1500` 的有效值。

| 既有挡位状态 | 新 CH15 输入 | 状态更新与本次动作 |
|---|---|---|
| 尚未建立基准 | `[900,1499]`，实机通常为 `1200` | 记录低挡，保持飞控当前模式 |
| 尚未建立基准 | `[1501,2100]`，实机通常为 `1700` | 记录高挡，保持飞控当前模式 |
| 已记录高挡 | `[900,1499]`，实机通常为 `1200` | 更新为低挡，发布 `flightModeRequested(true)`，请求一次 Return |
| 已记录低挡 | `[1501,2100]`，实机通常为 `1700` | 更新为高挡，发布 `flightModeRequested(false)`，请求一次 Hold |
| 已记录低挡 | `[900,1499]` 内持续上报 | 保持低挡并刷新输入时间，模式请求次数不增加 |
| 已记录高挡 | `[1501,2100]` 内持续上报 | 保持高挡并刷新输入时间，模式请求次数不增加 |
| 任意挡位或尚未建立基准 | `1500` | 刷新输入时间，保留已有挡位，不产生模式事件 |

**一次完整按钮操作。** 假设切换 4G 时按钮停在 `1700`，路由和 SDK 输入就绪后，程序记录“高挡”，飞控仍保持切换前的飞行模式。用户第一次按下按钮，CH15 变为 `1200`，程序发送一次 Return 请求。SDK 随后连续上报 `1200`，ID70 继续携带当前通道值，但 CH15 不增加 Return 请求。用户第二次按下，CH15 回到 `1700`，程序发送一次 Hold 请求。若进入 4G 时按钮原本停在 `1200`，程序先记录“低挡”；之后第一次按到 `1700` 时发送 Hold，再按到 `1200` 时发送 Return。

**实际 MAVLink 消息。** CH15 的原始 PWM 随其他通道一起通过 MAVLink 2 `RC_CHANNELS_OVERRIDE`（ID 70）发送，保持其在 `chan15_raw` 中的原值。挡位变化额外产生一条 `SET_MODE`（ID 11），通过 `Vehicle::sendMessageOnLinkThreadSafe(selectedLink, message)` 排入选中的 4G 链路；该条模式请求使用链路当前的 MAVLink 编码状态。发送者 system/component 取自 QGC 的 `MAVLinkProtocol`，目标 SYSID 取自所选 4G 链路识别的飞控。

| 字段或映射 | CH15 从低挡切到高挡：Hold | CH15 从高挡切到低挡：Return |
|---|---|---|
| 模式命令 | `SET_MODE`（ID 11） | `SET_MODE`（ID 11） |
| 目标 UDP 端点 | `119.45.168.211:62154` | `119.45.168.211:62154` |
| PX4 模式入口 | `Vehicle::pauseFlightMode()`，返回 Hold 名称 | `Vehicle::rtlFlightMode()`，返回 Return 名称 |
| `target_system` | 所选 4G 链路飞控心跳的 SYSID | 所选 4G 链路飞控心跳的 SYSID |
| `base_mode` | 保留最近心跳的其他模式位，设置 `MAV_MODE_FLAG_CUSTOM_MODE_ENABLED` | 保留最近心跳的其他模式位，设置 `MAV_MODE_FLAG_CUSTOM_MODE_ENABLED` |
| PX4 主模式与子模式 | `AUTO=4`、`LOITER=3` | `AUTO=4`、`RTL=5` |
| `custom_mode` | `0x03040000` | `0x05040000` |

**回读确认与界面显示。** ID11 排入发送后，控制器保存本次请求的 `custom_mode`，启动 `5000 ms` 确认窗口。窗口内，从同一 4G 链路、同一 SYSID 和 COMPID 收到 PX4 `HEARTBEAT`（ID 0），且 `base_mode` 含自定义模式标志、`custom_mode` 等于请求值时，记录本次模式已确认。飞行视图中的模式名称按飞控实际回传更新；按钮值只表达用户此次请求的模式。下一次变挡如果在确认窗口结束前发生，会用新请求替换待确认目标。确认窗口到期记录“未确认”并结束当前等待，模式请求按后续按钮变挡再次触发。

**输入恢复与重新建基准。** SDK 通道输入间隔达到 `350 ms`、整帧数据无效、QGC 进入后台、4G 控制路由改变或失效时，控制器清除 CH15 挡位基准，并结束对应的遥控转发状态。恢复后重新接收有效的 16 通道输入，首个非 `1500` 的 CH15 值再次用于记录当前挡位。切回 local 后，ID70 转发和本节的 CH15 模式控制一起停止；以后再次选择 4G 时，从建立路由和按钮基准开始新的操纵会话。

| 源码入口 | CH15 功能实现 |
|---|---|
| [UniRcFlightModePolicy.h](custom/src/Comms/UniRcFlightModePolicy.h) | `1500` 阈值、首次基准和变挡判断 |
| [UniRcOverrideController.cc](custom/src/Comms/UniRcOverrideController.cc) | 整帧输入、转发状态和 `flightModeRequested` 信号 |
| [UniRcOverridePolicy.h](custom/src/Comms/UniRcOverridePolicy.h) | 16 通道接受范围、`350 ms` 输入有效期和 `50 ms` ID70 周期 |
| [FlyViewLinkController.cc](custom/src/Comms/FlyViewLinkController.cc) | PX4 模式编码、所选链路发送及心跳确认 |
| [CustomPlugin.cc](custom/src/CustomPlugin.cc) | SDK 原始通道、4G 路由和模式请求信号连接 |

#### 3.11.5 飞控初始化与事件／翻译资源缓存

**初始化阶段权重。** 原生 `InitialConnectStateMachine` 的总权重为 18。进度计算为 `(已完成权重 + 当前阶段权重 × 子阶段进度) / 18`。

| 顺序 | 初始化内容 | 权重 | 完成后的累计进度 |
|---|---|---:|---:|
| 1～3 | 飞控版本、MAVLink 协议版本、标准飞行模式，各 1 | 3 | 16.7% |
| 4 | 通用／参数／事件／执行器等组件元数据 | 5 | 44.4% |
| 5 | 飞控参数值 | 5 | 72.2% |
| 6 | 任务 | 2 | 83.3% |
| 7～9 | 地理围栏、集结点、初始化完成通知，各 1 | 3 | 100% |

**资源加载模式。** “应用设置 → 常规 → 飞控说明资源 → 每次连接时联网更新”对应 `ComponentMetadata/ForceRefreshEnabled`，默认 false，持久保存。`beginVehicleSession()` 在车辆初始化会话开始时取得开关快照。

| 模式 | 缓存有效时 | 缓存缺失或校验失败时 | 网络失败时的本次结果 |
|---|---|---|---|
| 常规模式，开关关闭 | 先检查主地址和备用地址的匹配缓存，直接读取，无 HTTP 等待 | 按主地址、备用地址获取，成功校验后写入缓存 | 元数据获取失败结束本资源步骤并继续初始化；仅翻译失败时继续使用本次已获得的未翻译 JSON |
| 强制更新，开关开启 | 直接发起网络请求 | 直接发起网络请求 | 返回本次资源错误并继续初始化，本会话不回退旧缓存；持久副本保留供关闭开关后的会话使用 |

**以同一飞控再次连接为例。** 上一次成功取得事件元数据和当前语言的翻译资源后，程序保存文件及其身份信息。下次连接时，先根据飞控声明的 CRC、资源类型以及翻译地址和语言找到对应副本，再检查文件完整性与内容结构；所需缓存均有效时，相关资源步骤直接读取本地文件，无论电脑是否能访问互联网，都无需先等一次 HTTP 请求。飞控更换资源 CRC、切换语言或对应文件缺失时，程序为缺少的资源重新获取并更新缓存。

用户开启“每次连接时联网更新”后，新车辆初始化会话会记住这个选择，主地址和备用地址都按强制获取方式处理，即使本地已有有效副本也请求更新；本次下载失败则结束对应资源步骤，继续后续初始化，旧副本保留给关闭开关后的会话使用。这个开关持续保存，不会在一次更新后自动关闭；QGC 版本号本身也不决定缓存失效。

| 资源／限制 | 身份和内容校验 | 实现数据 |
|---|---|---|
| 元数据 JSON | 飞控声明 CRC、元数据类型、翻译标志组成标签；索引和 SHA-256 验证文件完整性；内容必须为 JSON 对象 | 标签格式 `%08x_%02i_%i`；目录 `QGCCompInfoCache`；最多 50 项 LRU |
| 翻译索引／语言文件 | 上下文含 component、类型、主／备用 CRC 与地址、translation URI、locale，结合实际 URL 生成键；验证 SHA-256 与结构 | 目录 `QGCCompInfoFileDownloadCache-resources-v1`；缓存 JSON 的 `version=2`；语言为 `QLocale::system().name()` |
| 语言索引 | 当前语言条目须含有效 HTTP(S) URL | JSON 索引 |
| 翻译文件 | TS 根节点，至少有带名称及有效译文的 context | XZ／LZMA 先解压校验；持久化保留原始数据及后缀 |
| 文件尺寸 | 元数据与翻译资源解压后内容的校验上限；翻译资源持久化的原始数据上限 | 64 MiB |
| 单次资源下载 | 覆盖连接、重定向和接收的总时限 | 15000 ms；真实网络请求使用 `AlwaysNetwork` |
| 通用下载 | 连续无数据超时／重定向上限 | 30000 ms／10 次 |

<a href="docs/assets/custom-development/diagrams/22-metadata-cache.svg"><img src="docs/assets/custom-development/diagrams/22-metadata-cache.svg" alt="飞控说明资源缓存与联网更新" width="50%" /></a>

**版本关联。** 元数据 JSON 以飞控声明的 `file_crc`、资源类型和翻译标志匹配标签，SHA-256 校验本地缓存内容完整性；翻译资源进一步按 URI、语言及缓存封装版本区分。QGC 程序版本号本身不是强制刷新键。没有有效飞控 CRC 的元数据按来源重新获取。`mftp://` 由 MAVLink FTP 处理，HTTP(S) 由 custom 下载器处理。

#### 3.11.6 Android USB Host 串口

**设备生命周期。** Java overlay 的 `QGCUsbSerialManager` 与 Qt 串口接口共同管理 USB Host 设备；板载 UART2 由 UniRC 的 POSIX 接口管理，详见 [3.7](#unirc)。

| 阶段 | 数据结构／方法 | 具体行为 |
|---|---|---|
| 发现 | `drivers`、`updateCurrentDriversLocked()`、`probeCurrentDrivers()` | 枚举 UsbManager，匹配默认驱动；CDC communication/data 接口组合可匹配通用 CDC-ACM |
| 授权 | `pendingPermissionRequests`、`requestUsbPermission()`、`handleUsbPermission()` | 保存进行中的授权请求与已拒绝状态，授权成功后更新发现信息 |
| 枚举至 Qt | `availableDevicesInfo()`、`formatDeviceInfo()` | 只返回已授权且包含串口的设备，以 deviceId 去重 |
| 打开 | `open()`、`openDriver()`、`deviceResourcesMap` | 选择设备第一个串口，建立端口和 I/O 管理器，按 Qt 参数配置 |
| 收发 | `read/write/writeAsync()`、`nativeDeviceNewData` | Java I/O 监听器交付字节，Qt Worker 在所属线程处理 |
| 关闭 | `close()`、`releaseDeviceResources()` | 使监听器失效，再停 I/O 并关闭端口；保留发现信息供重新打开 |
| 拔出／重插 | `handleUsbDeviceDetached/Attached()` | 拔出清除资源、发现和授权状态；重新插入重新枚举 |

#### 3.11.7 源码入口

| 实现文件 | 定位内容 |
|---|---|
| [FlyViewLinkController.cc](custom/src/Comms/FlyViewLinkController.cc)、[头文件](custom/src/Comms/FlyViewLinkController.h) | 方案状态机、目标身份、URL 切换、ID11 与心跳确认；超时常量在头文件 |
| [UniRcOverrideController.cc](custom/src/Comms/UniRcOverrideController.cc)、[UniRcOverridePolicy.h](custom/src/Comms/UniRcOverridePolicy.h)、[UniRcFlightModePolicy.h](custom/src/Comms/UniRcFlightModePolicy.h) | ID70 编码、20 Hz 调度、350 ms 失鲜、释放值、CH15 边沿 |
| [DefaultCommunicationLinkInstaller.cc](custom/src/Comms/DefaultCommunicationLinkInstaller.cc)、[UDPLink.cc](custom/src/Comms/UDPLink.cc) | 默认连接部署、固定对端收发、原生 UDP 线程接入 |
| [FlyViewLinkSettings.qml](custom/src/FlightDisplay/FlyViewLinkSettings.qml) | 方案按钮、两个 URL 的 Fact 绑定与编辑草稿 |
| [ComponentInformationManager.cc](custom/src/Vehicle/ComponentInformation/ComponentInformationManager.cc)、[ComponentInformationCache.cc](custom/src/Vehicle/ComponentInformation/ComponentInformationCache.cc) | 元数据 URI／CRC 选择、缓存读取、LRU 与 JSON 完整性 |
| [ComponentMetadataCache.cc](custom/src/Utilities/FileSystem/ComponentMetadataCache.cc)、[QGCCachedFileDownload.cc](custom/src/Utilities/FileSystem/QGCCachedFileDownload.cc)、[QGCFileDownload.cc](custom/src/Utilities/FileSystem/QGCFileDownload.cc) | 会话开关、翻译缓存、HTTP 策略、超时与完成通知 |
| [QGCUsbSerialManager.java](custom/android/src/org/mavlink/qgroundcontrol/QGCUsbSerialManager.java) | USB 发现、授权、端口 I/O 与资源清理 |

---

<a id="px4"></a>

### 3.12 PX4 固件插件与设备设置

#### 3.12.1 Factory、FirmwarePlugin 与 AutoPilotPlugin

**对象职责。** 产品使用 PX4 插件继承体系：Factory 选择固件插件，FirmwarePlugin 提供能力／飞行模式／工具栏策略，AutoPilotPlugin 生成设备设置组件，参数收发复用原生 `ParameterManager`。

**连接飞控后页面怎样生成。** QGC 从飞控身份中识别出 PX4 后，由产品 Factory 选中 `CustomFirmwarePlugin`，再为这架飞行器建立设备设置对象。等参数加载完成，设置对象根据普通／高级界面选项生成页面列表：普通模式提供 Safety，高级模式展开机架、传感器、遥控、电源、执行器等页面。用户在这些页面修改的仍是该飞控的参数 Fact，发送和回读由 ParameterManager 处理；产品插件负责决定开放哪些入口以及如何展示。

| 实现层 | 入口 | 具体处理 |
|---|---|---|
| 固件工厂 | `CustomFirmwarePluginFactoryImp`、`firmwarePluginForAutopilot()` | 对 `MAV_AUTOPILOT_PX4` 返回复用的 `CustomFirmwarePlugin`；支持列表声明 PX4／多旋翼，当前匹配函数按 autopilot 类型选择 |
| 固件插件 | `CustomFirmwarePlugin::autopilotPlugin()` | 为每个 Vehicle 创建 `CustomAutoPilotPlugin`，由 Vehicle 生命周期管理 |
| 组件列表 | `CustomAutoPilotPlugin::vehicleComponents()` | 列表为空、Vehicle 存在、`parametersReady()=true` 且 `_incorrectParameterVersion=false` 时，按 `showAdvancedUI()` 生成列表，并为各组件注册 `setupTriggerSignals()` |
| 组件刷新 | `_advancedChanged()` | 清空列表缓存，发布 `vehicleComponentsChanged`，后续查询按新 UI 状态重建 |

<a href="docs/assets/custom-development/diagrams/23-px4-integration.svg"><img src="docs/assets/custom-development/diagrams/23-px4-integration.svg" alt="PX4 产品插件与设备设置组件" width="50%" /></a>

#### 3.12.2 飞行模式与设备组件

**常规模式列表。** 产品将以下三种 PX4 模式标记为 `canBeSet=true`；其他模式仍可按遥测识别和显示。CH15 使用其中的 Hold／Return，报文与阈值见 [3.11.4](#comms)。

| 显示名称 | PX4 枚举 | 主模式／子模式 | `custom_mode` |
|---|---|---|---|
| Hold，悬停／暂停 | `AUTO_LOITER` | AUTO=4，LOITER=3 | `0x03040000` |
| Mission，任务 | `AUTO_MISSION` | AUTO=4，MISSION=4 | `0x04040000` |
| Return，返航 | `AUTO_RTL` | AUTO=4，RTL=5 | `0x05040000` |

**设备设置组件。** `QGCCorePlugin::showAdvancedUI` 控制页面列表，类成员初值为 true。false 时仅包含 Safety，true 时按下表生成完整列表。属性变化发出 `showAdvancedUIChanged`，`CustomAutoPilotPlugin::_advancedChanged()` 清空列表并通知页面重新查询。设备页面继续使用原生 PX4 参数、配置完成状态及触发信号。

| 页面模式 | 按当前代码的组件顺序 |
|---|---|
| 普通 | Safety |
| 高级 | Airframe → Sensors → Radio → Flight Modes → Power → Actuators 或 Motors → Safety → Tuning |
| 执行器页选择 | 调用 `actuators()->init()`；`showUi()` 可用时使用 Actuators，否则使用 Motors |

#### 3.12.3 工具栏、云台能力与元数据

**工具栏资源组装。** `toolIndicators()` 基于原生列表生成一次缓存：移除原生 RC RSSI，将 Battery 位置替换为 `PowerSystemIndicator`，其后插入 `FuelStatusIndicator`，GPS 后插入 `ProximityRadarIndicator`。缺少对应锚点时追加到列表。

| 定制项 | 当前值／行为 | 下游功能 |
|---|---|---|
| 原生云台能力声明 | pitch=true、yaw=true、roll=false | Vehicle 的 MAVLink 云台能力；Rouke 独立 53022 三轴控制见 [3.4](#rouke) |
| 电压阈值元数据 | `UAVCAN_POW_LOW=47.4`、`UAVCAN_POW_CRITI=45.6`、`UAVCAN_POW_EMERG=44.4` V | 分组 `UAVCAN`、显示 2 位小数、步进 0.1、标记飞控重启生效；实际参数值来自飞控 |
| 电源工具栏 | 电池测量、FCS 控制与机载电脑扩展遥测 | [3.9 电源与燃料](#power) |
| 时钟发送诊断 | 观察原生 `SYSTEM_TIME`（ID 2）的 sender、seq、Unix 微秒、boot 毫秒 | `adjustOutgoingMavlinkMessageThreadSafe()`；类别 `gcs.custom.video.clockdiagnostics` 的 debug 开关控制日志 |

**构建选择。** `CustomOverrides.cmake` 开启 `QGC_DISABLE_APM_MAVLINK`、`QGC_DISABLE_APM_PLUGIN`、`QGC_DISABLE_APM_PLUGIN_FACTORY`、`QGC_DISABLE_PX4_PLUGIN_FACTORY`；产品的 PX4 Factory 由 custom 注册。

| 源码 | 定位内容 |
|---|---|
| [CustomFirmwarePluginFactory.cc](custom/src/FirmwarePlugin/CustomFirmwarePluginFactory.cc) | 固件类型选择与共享插件对象 |
| [CustomFirmwarePlugin.cc](custom/src/FirmwarePlugin/CustomFirmwarePlugin.cc) | 模式列表、工具栏插入顺序、能力与阈值元数据 |
| [CustomAutoPilotPlugin.cc](custom/src/AutoPilotPlugin/CustomAutoPilotPlugin.cc) | 参数就绪条件、普通／高级组件生成 |
| [PX4 设备组件](src/AutoPilotPlugins/PX4/) | 被复用的设备页面与参数控制器 |

---

<a id="settings"></a>

### 3.13 设置持久化、界面布局与翻译

#### 3.13.1 SettingsGroup／Fact 配置链

**本地配置模型。** JSON 元数据定义键名、类型、默认值、范围和单位；SettingsGroup 创建 Fact，SettingsFact 写入 QSettings；QML 与业务控制器引用同一个 Fact 实例。默认值在该键尚未保存时生效，已有保存值优先。

**两个入口怎样显示同一个设置。** 例如第二路 RTSP 地址可以在应用设置的视频页修改，也可以在飞行视图的快捷设置页修改。两处输入框绑定同一个 `secondaryRtspUrl` Fact：一处提交后，另一处通过绑定立即显示新值，DualVideoManager 也收到变更通知并应用新地址。QSettings 将提交值保存在本机，下一次启动重新创建 Fact 时恢复该值。Rouke 三轴最大速度采用相同方式，让飞行视图设置页与载荷控制页共用同一配置。

<a href="docs/assets/custom-development/diagrams/24-settings-binding.svg"><img src="docs/assets/custom-development/diagrams/24-settings-binding.svg" alt="设置持久化与运行状态绑定" width="50%" /></a>

| 配置对象 | 持久化分组／键 | 主要配置与消费方 |
|---|---|---|
| `Viewer3DSettings` | `Viewer3D` | 场景来源、模型路径、地理配准；具体数值见 [3.1](#viewer3d) |
| `FlyViewCustomSettings` | `FlyView` | `showHeadingCompassBar=false`、`showGimbalHeadingCompassBar=false`；`proximityRadarAlertDistance=5.0 m`，范围 `[0.1,100.0]`，1 位小数 |
| `GimbalControlSettings` | `GimbalControl` | A8／Rouke 端点、遥控 SDK、媒体、解码策略与三轴速度；分组数值见 [3.3](#a8)、[3.4](#rouke)、[3.7](#unirc) |
| 原生 `VideoSettings` | `Video` | 第一路 URL、视频来源、录制容器和容量 |
| `VideoCustomSettings` | `Video/secondaryRtspUrl` | 默认 `rtsp://192.168.144.100:8554/live`；字符串为空时第二路停用 |
| `FuelCellTelemetrySettings` | `FuelCellTelemetry` | `boxAddress=192.168.144.110`，`boxPort=14602`、范围 `[1,65535]`；供扩展燃料遥测使用 |
| 组件资源更新 | `ComponentMetadata/ForceRefreshEnabled` | bool，默认 false，初始化会话读取；详见 [3.11](#comms) |
| 原生 `AppSettings` | `appFontPointSize` | uint32，`[6,48] pt`；Android 初始值 11 pt；桌面未配置时采用 Qt 默认字体点数；后续使用已保存值 |

**数据所有者。** 飞控参数由 `ParameterManager` 管理；相机已确认参数由 `RoukePayloadController` 管理；页面草稿由参数控件管理。三个层次分别对应“设备配置”“设备报告”“尚未提交的编辑”，状态显示绑定各自的数据源。

**Fact 运行路径。** 以第二路 URL 为例：`VideoCustom.SettingsGroup.json` → `DECLARE_SETTINGSFACT(secondaryRtspUrl)` → `CustomPlugin.videoCustomSettings` → 视频设置页／飞行页共用输入 → `rawValueChanged` → `DualVideoManager` 停止旧会话并应用新地址。

**已保存配置的初始化处理。** `VideoCustomSettings` 和 `GimbalControlSettings` 在创建 Fact 前检查以下键，并按条件写回 QSettings。

| 配置项／标记 | 触发条件 | 写入结果 |
|---|---|---|
| `Video/secondaryRtspUrl` | 此键不存在且存在 `GimbalControl/mt11RtspUrl` | 导入该键的地址；遇到下行列出的两个地址时转换为 Rouke 地址 |
| `Video/roukeRtspMigrationVersion` | 标记 `<1`，第二路地址为 `rtsp://192.168.144.25:8554/video1` 或 `rtsp://192.168.144.24:8554/video1` | 地址写为 `rtsp://192.168.144.100:8554/live`，标记写为 `1`；其他地址和显式空值保持 |
| `GimbalControl/mt11SdkHostDefaultMigrationVersion` | 标记 `<1` 且 `mt11SdkHost=192.168.144.25` | 主机改为 `192.168.144.24`，标记写为 `1` |
| `GimbalControl/uniRcBluetoothAddressMigrationVersion` | 标记 `<1`，`uniRcSdkBluetoothAddress` 不存在或去空白后为空 | MAC 写为 `41:42:9E:3D:A5:D2`，标记写为 `1` |

每个版本标记小于 `1` 时执行对应检查，检查结束后将该标记置为 `1`；未满足地址替换条件的已保存值保留。三轴速度的已保存上限在 Fact 加载前执行 [3.4.11 三轴速度归一化、离散档位与方向](#rouke-speed-mapping) 的档位归一化。

#### 3.13.2 飞行视图相机入口与弹层

**右侧展开状态。** `FlyViewTopRightColumnLayout` 持有 `_cameraControlsExpanded`，默认 false。相机图标位于最右侧，其下为链路设置图标；相机栏向左展开。折叠时保留已加载控件实例，以保留草稿、录制状态和主画面选择。

| UI 事件 | 相机栏／设置页行为 | 代码状态 |
|---|---|---|
| 点击相机入口 | 在收起与展开之间切换；展开时关闭链路弹层并按当前主视频同步载荷选择 | `_cameraControlsExpanded` |
| Video 1 成为主画面 | 选择 A8 控制栏 | `_selectedCamera=0` |
| Video 2 成为主画面 | 选择 Rouke 控制栏 | `_selectedCamera=1` |
| 地图／任务成为主画面 | 保留已有相机选择；被禁用的模块按可用模块归一化 | `syncCameraToMainView()` |
| 点击链路设置入口 | 收起相机栏，直接打开含“通信／视频”竖向导航的弹层 | `FlyViewLinkSettings.showPage(0)` |
| A8、Rouke 均停用 | 使用原生相机控制组件 | `_usePrivateCameraControl=false` |
| 相机控制入口的提示词 | 默认延迟 450 ms 显示，显示 2000 ms 后自动收起；A8 倍率提示延迟为 350 ms | `CameraControlToolTip.qml` 的 `delay/timeout`，倍率控件局部覆盖 `delay` |

**Rouke 设置布局。** 设置页分为相机参数、测距拍照、设备校时、控制四页，使用左侧竖向图标导航和独立纵向滚动。确认值、编辑输入与提交状态分列；浅色输入框和应用按钮使用统一尺寸。具体参数字段及状态见 [3.4](#rouke)。

**主视频与控制栏怎样对应。** 假设当前主画面是 A8，用户把 Rouke 的 PIP 辅窗点成主画面，布局会把 `mainViewKey` 更新为 `video2`，相机选择随之转到 Rouke。如果相机栏正处于收起状态，程序仍保留新的对应关系，之后点击相机入口即可展开 Rouke 控制栏；若切到地图作为主画面，则继续保留上次选择。弹层的展开与关闭只管理界面，媒体录制、设备状态和遥控输入由各自 Manager 持续管理。

**提示框尺寸。** 共用 `CameraControlToolTip` 最大宽度为 `defaultFontPixelWidth×36`，内边距为 `defaultFontPixelHeight×0.5`，圆角为 `defaultFontPixelHeight×0.35`。文字使用小号应用字体、中等字重和自动换行；白色背景配深色文字及浅灰边框。

#### 3.13.3 自适应设置页面

**字体度量布局。** 页面尺寸使用 `ScreenTools.defaultFontPixelWidth/Height`，使字号变化同步影响行高、宽度和滚动区域。

| 组件 | 当前布局规则 | 作用 |
|---|---|---|
| `FlyViewSettingsPage` | 页宽 `<字宽×60` 时页边距为 `字宽×1.5`，否则为 `字宽×3`；内容宽为 `min(字宽×100, max(0, 视口宽−2×页边距))`，字宽为 `defaultFontPixelWidth` | 内容居中、纵向滚动 |
| `FlyViewSettingsRow` | 宽度 `< defaultFontPixelWidth × 66` 时一列，否则两列；默认控件宽度 `defaultFontPixelWidth × 26` | 窄屏标签与控件上下排，宽屏左右排 |
| 同行间距 | 列间距 `defaultFontPixelWidth × 3`；行间距 `defaultFontPixelHeight ×0.35` | 统一标签及输入区对齐 |
| Fact 编辑组件 | `FlyViewFactTextField/Switch/ComboBox` 接收 Fact | 数值校验、枚举选择和持久化共用原生接口 |
| Android 字号 | 初始 11 pt；范围 `[6,48] pt`；常规设置每次增减 1 pt | 比例为 `round(appFontPointSize/platformFontPointSize×100)%`；14 pt 基准时 11 pt 显示 79%，11 pt 基准时显示 100% |

Android 的 `platformFontPointSize` 在 `Screen.width / realPixelDensity < 120` 时为 11 pt，否则为 14 pt。页面使用保存的 `appFontPointSize` 计算实际尺寸及比例。

**页面内容。** 飞行视图设置按飞行功能、Instrument Panel、云台相机、Viewer3D 分组；UniRC 根据接口选择显示 Bluetooth MAC 或 UART2 信息，SDK 激活时显示 CH1～CH16，其他状态显示 `--`。视频设置使用原生自适应容器，并绑定两路 RTSP Fact。

#### 3.13.4 产品翻译资源

**C++／QML 文案。** C++ `tr()`、QML `qsTr()` 进入独立 custom 翻译上下文。`custom-lupdate.sh` 提取 `custom.ts` 源模板及语言 TS，根构建通过 `qt_add_translations()` 编译 `custom_*.ts`，QM 打包至 `:/i18n`；`CustomPlugin::init()` 按 locale 加载 `custom_` 译者。

**文案从源码到中文界面的过程。** 开发者在 C++ 或 QML 中使用可翻译字符串后，提取工具会把原文及其上下文写入 TS 文件；语言文件记录原文到译文的对应关系。构建时生成 QM 供运行时快速查找，应用启动后按当前语言加载。设置 JSON 的名称和枚举通过设置翻译资源加载；飞控事件说明通过事件元数据及其语言资源加载。

| 文案种类 | 提取／运行入口 | 对应资源 |
|---|---|---|
| 产品 C++／QML | `custom/translations/custom-lupdate.sh`；可通过 `LUPDATE` 指定 Qt 工具 | `custom_zh_CN.ts` 等语言文件；源模板 `custom.ts` 不参与运行时打包 |
| Settings JSON 描述／枚举 | 原生 JSON 提取流程；`JsonHelper` 按上下文查询 | `translations/qgc_json_*.ts` |
| 飞控事件／参数说明的翻译 | 组件元数据提供的语言索引和 TS 下载 | 采用 [3.11](#comms) 的资源身份、缓存及更新模式 |

#### 3.13.5 源码入口

| 源码 | 定位内容 |
|---|---|
| [GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json)、[GimbalControlSettings.cc](custom/src/Gimbal/GimbalControlSettings.cc) | 载荷／SDK／媒体默认值、Fact 与初始化迁移 |
| [FlyViewCustom.SettingsGroup.json](custom/src/Settings/FlyViewCustom.SettingsGroup.json)、[VideoCustomSettings.cc](custom/src/Settings/VideoCustomSettings.cc) | 罗盘／雷达与第二路地址持久化 |
| [FuelCellTelemetrySettings.cc](custom/src/Settings/FuelCellTelemetrySettings.cc) | 单例设置、IPv4 地址校验和端口 Fact |
| [FlyViewTopRightColumnLayout.qml](custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml) | 相机折叠／展开、PIP 对应选择、链路弹层 |
| [CameraControlToolTip.qml](custom/src/FlightDisplay/CameraControlToolTip.qml) | 提示框延迟、自动收起时限、字体度量和统一颜色 |
| [FlyViewSettings.qml](custom/src/UI/AppSettings/FlyViewSettings.qml)、[VideoSettings.qml](custom/src/UI/AppSettings/VideoSettings.qml)、[GeneralSettings.qml](custom/src/UI/AppSettings/GeneralSettings.qml) | 三个应用设置入口 |
| [FlyViewSettingsRow.qml](custom/src/UI/AppSettings/FlyViewSettingsRow.qml)、[FlyViewSettingsPage.qml](custom/src/UI/AppSettings/FlyViewSettingsPage.qml) | 宽窄屏分列阈值、内容宽度及滚动 |
| [CustomPlugin.cc](custom/src/CustomPlugin.cc)、[custom.qrc](custom/custom.qrc) | 设置实例、字号默认、翻译加载、QML 覆盖资源 |

---

<a id="verification"></a>

## 4. 构建配置与诊断接口

### 4.1 产品构建与 MAVLink 依赖

**工具链和模块选择。** 构建入口为根 `CMakeLists.txt`，产品覆盖值由 `custom/cmake/CustomOverrides.cmake` 写入。

**构建配置如何决定实际内容。** Qt Kit 先确定目标平台、编译器和 Qt 版本，根工程再加载 custom 的产品配置，把对应源码、QML 和平台资源加入应用。MAVLink 头文件按固定提交获取，因此这里列出的提交号代表本工程要求的协议版本。测试开关决定是否把专项验证程序加入构建；具体业务对象仍由正常应用目标编译。

| 配置 | 当前代码值／作用 |
|---|---|
| 应用名 | `Custom-QGroundControl` |
| CMake／C++ | CMake 3.25 及以上；C++20 |
| Qt | 普通配置限定 Qt 6.8.3；Herelink 分支使用 Qt 6.6.3 |
| Android NDK | Qt 6.8.3 对应 26.1；Herelink Qt 6.6.3 对应 25.1 |
| 产品 Qt 依赖 | Bluetooth、Quick3D、Quick3DAssetUtils；Google 3D Maps 以 WebEngineQuick 构建能力决定是否可用 |
| 视频后端 | RTSP 管线及 Android MediaCodec 适配使用 GStreamer |
| Viewer3D | `QGC_VIEWER3D=OFF`，由 custom 收集扩展实现及原生公共源文件 |
| 测试入口 | `QGC_CUSTOM_BUILD_TESTING` 默认 OFF；仅 ON 且 `CMAKE_BUILD_TYPE=Debug` 时同时启用 `QGC_BUILD_TESTING`、`BUILD_TESTING` |
| custom 独立测试 | `QGC_BUILD_TESTING AND NOT ANDROID AND NOT IOS` 时加入桌面测试目标 |
| MAVLink 仓库 | `https://github.com/Glados07/c_library_v2.git` |
| MAVLink 固定提交 | `3b95f158e8f299180b602a18d5e5780f1d8bf0d3` |
| 方言 | 团队 `all`：原生消息、Rouke ID53022、FCS ID61000～61003 |
| Rouke 外层契约 | `VK_PAYLOAD_DATA_RELAY`（ID 53022）的消息 payload 声明长度为 132 字节，不含 MAVLink 2 帧头、CRC 和签名；`CRC_EXTRA=37` |

**编译入口。** 在已由 Qt Kit 配置的构建目录中，可使用以下命令切换测试开关。`src/MAVLink/CMakeLists.txt` 经 CPM 按上述固定提交获取头文件；`custom/src/MAVLink/CMakeLists.txt` 提供团队头文件与原生枚举的编译接口适配。

```sh
cmake -S . -B build/Desktop_Qt_6_8_3-Debug -DCMAKE_BUILD_TYPE=Debug -DQGC_CUSTOM_BUILD_TESTING=OFF
cmake --build build/Desktop_Qt_6_8_3-Debug --config Debug --parallel 4
```

```sh
cmake -S . -B build/Desktop_Qt_6_8_3-Debug -DCMAKE_BUILD_TYPE=Debug -DQGC_CUSTOM_BUILD_TESTING=ON
cmake --build build/Desktop_Qt_6_8_3-Debug --config Debug --target check_rouke_payload
```

### 4.2 模块验证入口

| 模块 | 构建目标／脚本 | 覆盖的具体逻辑 |
|---|---|---|
| Rouke | `check_rouke_payload` | 53022 编码、分片重组、参数事务、三轴速度、CH14 回中、OSDK／PSDK 心跳与自动／手动校时 |
| A8 SDK | `check_siyi_protocol` | SIYI 帧与 CRC、命令字段、倍率能力和速度／绝对倍率策略 |
| 本地媒体 | `check_gimbal_media_session_policy`、`check_gimbal_photo_capture_policy` | receiver 归属、媒体会话、照片源与结束条件 |
| 云台姿态 | `check_gimbal_center_coordinator`、`check_gimbal_mode_sync` | 控制权、CH10 动作、模式事务和回读 |
| 姿态遥测 | `check_gimbal_heading_telemetry`、`check_gimbal_azimuth_policy`、`check_gimbal_azimuth_provider` | 坐标系与方位角换算、数据有效期 |
| UniRC SDK | `check_unirc_protocol`、`check_unirc_link_status`、`check_unirc_serial_port` | 通道和图传帧、输入策略、串口及超时 |
| 4G 遥控 | `check_unirc_override` | ID70 真正线帧与 CRC、20 Hz、350 ms 失鲜、释放、CH15 首帧和阈值边沿 |
| 链路方案 | `check_flyview_link` | local／4G 自动切换、双向 URL 切换、固定 UDP 对端、ID11 编码及心跳确认 |
| FCS 控制与遥测 | `FuelCellControllerManagerTest` | ID61000／61001 请求及确认、重发、会话变化、ID61002 UDP 采样和有效位 |
| 初始化下载 | `check_file_download_recovery` | HTTP 超时／重定向、缓存命中、资源身份、强制刷新及完成回调 |
| 元数据缓存 | `check_component_metadata_cache` | SHA-256、同标签替换、写入与 LRU |
| 视频策略 | `check_a8_rtsp_recovery_policy`、`check_android_h265_decoder_route_policy` | 断流恢复、重试和 decoder 候选选择 |
| 硬解适配 | [AndroidHardwareAdapterIntegration](custom/test/VideoManager/VideoReceiver/GStreamer/AndroidHardwareAdapterIntegration/README.md) | GStreamer parser／decodebin 与生产适配器的格式协商 |
| 相机与链路 UI | [CameraControlPreviewTest.py](custom/test/FlightDisplay/CameraControlPreviewTest.py)、[RoukeCameraControlTest.py](custom/test/FlightDisplay/RoukeCameraControlTest.py) | 生产 QML、折叠栏／PIP、参数草稿、确认状态、共享 Fact、滚动和屏幕边界 |
| 设置布局 | [FlyViewSettingsLayout](custom/test/UI/FlyViewSettingsLayout/README.md) | 多尺寸、字号、主题与 Fact 写回 |

**测试执行方式。** `check_*` 目标构建并运行对应专项；测试程序也可通过 `ctest --test-dir <构建目录> -R <名称表达式> --output-on-failure` 单独筛选。QML 脚本加载生产资源并以服务替身提供运行状态；设备 SDK、实际解码器和网络输入的现场信息由下节采集接口记录。

### 4.3 遥控器与机载端日志采集

**采集入口。** [rouke-diagnostics-capture.sh](custom/tools/rouke-diagnostics-capture.sh) 在 Ubuntu 使用 ADB 导出遥控器日志，使用 SSH 导出机载电脑／载荷的进程、时间和网络数据。详细执行步骤集中在[采集使用说明](custom/tools/rouke-diagnostics-capture-使用说明.md)。

<a href="docs/assets/custom-development/diagrams/25-diagnostics-capture.svg"><img src="docs/assets/custom-development/diagrams/25-diagnostics-capture.svg" alt="遥控器与机载端诊断日志采集" width="50%" /></a>

| 命令／变量 | 内容与默认值 |
|---|---|
| `ssh-start osdk user@host`／`ssh-start psdk user@host` | 在对应目标启动后台采集；`osdk`／`psdk` 为采集标签 |
| `start`／`status`／`finish` | 启动遥控器采集、查看状态、导出 `rouke-diagnostics-*.tar.gz` |
| `ssh-status`／`ssh-finish` | 查询／导出 `rouke-ssh-<role>-*.tar.gz` |
| `ROUKE_CAPTURE_SECONDS` | 默认 1200 s，范围 `[180,3600]`；ADB／SSH 各自计时 |
| `ROUKE_CAPTURE_OUTPUT_DIR` | 默认 Ubuntu 用户主目录 |
| `ANDROID_SERIAL` | 指定 ADB 设备 |
| `ROUKE_SSH_PORT` | 可选整数 `[1,65535]`；未设置时使用 OpenSSH／SSH 配置中的端口 |
| `ROUKE_CAPTURE_VERBOSE_VIDEO` | 默认 0；设为 1 采集详细视频日志 |
| Android logcat | 采集 `main/system/crash/events` 四个 buffer、全部 PID；每文件 16384 KiB，31 个轮转文件加当前文件，共约 512 MiB；包含 QGC、MediaCodec 服务和系统日志 |

**索引与观测节点。** 索引保留原文件名和行号。将操作时刻、设备启动标识及单调时钟与报文内容关联，可定位每个阶段的输入和结果。

**怎样把日志还原成一次操作。** 以读取 ISO 为例，先按操作时间在 `index-payload.txt` 找到请求命令与发送记录，再看 `index-53022-raw.txt` 是否出现外层回包，最后回到业务日志确认内层 JSON 是否重组完成、命令是否匹配、参数是否更新。视频则按同一 receiver 和管线代次依次查看收到压缩数据、解码器产出图像、sink 显示三个阶段。每一层都有明确输入和输出，把相邻阶段对起来就能确定处理停在哪一步。

| 数据文件／日志 | 观测内容 | 关联键 |
|---|---|---|
| `index-video.txt` | RTSP 协商、压缩源首帧、decoder 输出、sink 显示 | URI、receiver、generation |
| `index-payload.txt` | 53022 发包、UDP 写入、内层重组、业务响应、参数确认 | session、命令、来源／目标、serial |
| `index-53022-raw.txt` | QGC 应用入口的外层 53022 字段和 data | lane／session／sample；累计量 `ROUKE_WIRE_TOTAL` |
| `index-time-sync.txt` | peer-online/offline、自动通信周期、校时目标和结果 | cycle、target、trigger、result、code、serial |
| `index-rc.txt` | SDK 通道、三轴速度、回中与停止 | 通道值、目标命令、发送时间 |
| `index-network.txt`、网络快照 | socket 绑定、队列、网卡／UDP 计数和进程负载 | 端口、socket inode、采样时刻 |
| 原始 QGC 日志的 `gcs.custom.flyviewlink`、`gcs.custom.communicationlink.rcoverride` | 方案及飞控身份、RC 释放、CH15 变挡、SET_MODE（ID 11）排队与心跳确认 | 端点、target、custom_mode |
| SSH `control.pcap*`、`journal.txt`、进程／socket 快照 | 该机载节点的网络报文、服务运行及程序输出 | 端口、PID、运行映像哈希、时间 |
| SSH `clock-samples.txt`、起止快照 | 目标设备实际系统时间 | boot 标识、uptime、epoch／wall |
| `coverage.txt`、`capture-status.txt`、`observation.txt` | 采集区间、已生成文件、操作及现场现象 | 本轮采集会话 |

**53022 统计层次。** `ROUKE_RX_TRANSPORT.relay` 为来源匹配且 CRC 有效的外层 53022，`other` 为其他 MAVLink；`ROUKE_RX_INNER.valid/matched` 为完整内层帧及路由匹配数，`ROUKE_RX cmd` 对应业务响应。`ROUKE_WIRE_FRAME` 是独立 UDP 接收的原始线帧，`ROUKE_WIRE_PAYLOAD` 是原生入口解析后的 payload；两者通过 `representation` 区分。

**采样频率和时钟。** 原始详细样本每入口每秒最多 4 个、累计最多 240 个，累计统计持续输出。校时过程可能改变墙钟，单设备顺序按 boot／uptime 或 elapsed 关联，跨设备按同一命令和报文关联。视频对照可用“关闭 → 开启 → 关闭”三个 30～60 s 阶段，记录各阶段同一参数的请求与回执。
