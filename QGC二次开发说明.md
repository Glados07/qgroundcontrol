# QGC 二次开发说明

| 项目 | 当前工程信息 |
|---|---|
| 工程／分支 | `qgroundcontrol_viewer3d`／`SecDev/rouke` |
| 产品应用 | `Custom-QGroundControl` |
| 主要实现 | Qt 6、C++20、QML、MAVLink 2、GStreamer、Android JNI／POSIX 串口 |
| 产品代码目录 | `custom/src/` 按原生 `src/` 的模块划分，平台资源位于 `custom/android/` |
| 源码核对日期 | 2026-12-12 |

## 功能模块导航

| 功能分组 | 模块入口 | 具体功能 |
|---|---|---|
| **三维场景** | **[3.1 Viewer3D 三维飞行视图](#viewer3d)** | 在三维地图上叠加飞行器、航点和任务航线，显示它们与地形或外部模型的相对位置。 |
|  | &emsp;[3.1.1 地图源选择](#scene-sources) | 依次判断 Google 3D 在线地图、外部三维模型和本地 OSM 建筑的启用条件，确定场景来源。 |
|  | &emsp;[3.1.2 场景加载与更新](#scene-loading) | 解析 OSM 建筑、转换外部模型或加载在线地图，随飞行器位置和任务变化更新场景。 |
|  | &emsp;[3.1.3 模型配准参数](#scene-settings) | 配置模型原点经纬度、海拔、单位换算比例、缩放倍数和绕 Z 轴的旋转角。 |
|  | &emsp;[3.1.4 坐标与高度换算](#scene-coordinates) | 将 WGS84 坐标转为局部 ENU 坐标，本地场景按每米 10 个场景单位换算飞行器与航点高度。 |
|  | &emsp;[3.1.5 三维视图源码](#scene-source-files) | 从 Viewer3D.qml 定位场景入口、地图解析、模型导入和航线绘制代码。 |
| **视频显示** | **[3.2 双路 RTSP 视频与 PIP](#video)** | 独立接收 A8 Mini 和 Rouke 视频，在地图与两路视频之间切换主画面。 |
|  | &emsp;[3.2.1 视频接收与分流](#video-receivers) | Video 1 绑定 A8 Mini，Video 2 绑定 Rouke。各路分别处理画面显示、截图和录像。 |
|  | &emsp;[3.2.2 RTSP 地址同步](#video-settings) | 应用设置和飞行视图共享两路 RTSP 地址，Local 与 4G 双向切换时，在目标链路收到有效飞控心跳后更新第一路视频地址。 |
|  | &emsp;[3.2.3 码流与 Android 硬解](#android-codecs) | 对比 A8 Mini（H.265，1080p25）与 Rouke（H.264，720p30）的实测规格，列出 CAPS 和 MediaCodec 硬解条件。 |
|  | &emsp;[3.2.4 首帧与断流恢复](#video-recovery) | 跟踪接收、解码和显示首帧，处理 A8 停帧、断流重连和第二路图形资源重建。 |
|  | &emsp;[3.2.5 PIP 与相机栏联动](#pip-camera) | 视频切入主画面时选中对应相机，地图切回主画面时保留当前选择。 |
|  | &emsp;[3.2.6 视频链路源码](#video-source-files) | 定位双路接收器、Android 解码适配器、断流恢复策略和 PIP 布局文件。 |
| **相机控制** | **[3.3 SIYI A8 Mini](#a8)** | 通过 SIYI SDK 控制变倍、拍照和录像，结合遥控通道操作云台与镜头。 |
|  | &emsp;[3.3.1 相机栏与视频源](#a8-controls) | 相机栏通过 UDP 发送设备命令，调用 Video 1 完成本地截图和录制。 |
|  | &emsp;[3.3.2 在线检测与倍率上限](#a8-connection) | 用 `0x0A` 应答判断在线，连接后读取卡录参数和最大倍率。连续 8 秒没有有效状态应答时重新探测。 |
|  | &emsp;[3.3.3 SIYI 帧与命令](#a8-protocol) | 按帧头、长度、命令字和 CRC16 校验报文，解析相机状态、倍率及拍摄反馈。 |
|  | &emsp;[3.3.4 步进与连续变倍](#a8-zoom) | 按压不足 420 ms 时步进变倍，长按连续变倍，松手后停止并回读实际倍率。 |
|  | &emsp;[3.3.5 拍照、录像与 SD 卡](#a8-capture) | 分别统计设备拍照与本地截图，使用同一按钮启停录像，依据状态回报更新 SD 卡指示和计时。 |
|  | &emsp;[3.3.6 CH7～CH10 遥控](#a8-rc-channels) | CH7 偏航或 CH8 俯仰输入将下一次 CH10 动作设为回中。CH9 控制变倍。CH10 通过 MAVLink 交替请求回中和俯视 90°，每次启动动作时通过 SIYI SDK 将 A8 Mini 设为 1.0×。 |
|  | &emsp;[3.3.7 A8 控制源码](#a8-source-files) | 定位相机控制栏、SIYI 协议收发、倍率计算、通道判定与 CH10 动作处理代码。 |
| **载荷控制** | **[3.4 Rouke 相机与三轴云台](#rouke)** | 通过机载电脑转发相机与云台命令，管理参数读写、TOF 拍照和双设备校时。 |
|  | &emsp;[3.4.1 视频与控制链路](#rouke-links) | Video 2 从载荷拉取 RTSP 视频，控制命令和设备回执经机载电脑转发。 |
|  | &emsp;[3.4.2 载荷在线判定](#rouke-connection) | 按 UDP 端点和载荷地址码匹配回包，连续 10 秒未收到有效载荷帧时标记离线。 |
|  | &emsp;[3.4.3 一级相机栏与设置页](#rouke-controls) | 切换 LR1／OV2735 视角和 `AF_S`／`MF` 对焦模式，执行一次对焦、存储焦距值，进入相机参数、测距拍照、设备校时和控制四个页面。 |
|  | &emsp;[3.4.4 参数字段与索引](#rouke-parameters) | 列出 ISO、白平衡、对焦、三档快门、23 档光圈、成像质量、图片大小和测距参数的取值。 |
|  | &emsp;[3.4.5 参数读取与写后确认](#rouke-parameter-sync) | 在配置生效、视频首帧和通信就绪时分阶段读取参数，支持手动刷新与写后回读。 |
|  | &emsp;[3.4.6 TOF 触发拍照与实时测距](#rouke-tof) | 设置触发距离阈值，显示实时距离。每轮拍照 3 次后，按载荷推送同步触发开关和一级栏高亮状态。 |
|  | &emsp;[3.4.7 MAVLink ID 53022](#rouke-protocol) | 用 `VK_PAYLOAD_DATA_RELAY`（ID 53022）传输内层命令帧，每片最多 128 字节，接收后重组并匹配回执。 |
|  | &emsp;[3.4.8 相机命令与回执](#rouke-commands) | 核对视角切换、对焦模式、一次对焦、焦距存储、拍照、录像和云台动作的请求与回执，查询 SD 卡容量并处理程序退出请求。 |
|  | &emsp;[3.4.9 机载电脑与载荷校时](#rouke-time) | 收到机载电脑心跳后等候载荷心跳，最长 10 秒。载荷在线时经 8888 校时，离线时经 14603 为机载电脑校时。 |
|  | &emsp;[3.4.10 CH11～CH14 遥控](#rouke-rc-channels) | CH11 控制偏航、CH12 控制俯仰、CH13 控制横滚、CH14 触发回中，分别判断中位与解锁条件。 |
|  | &emsp;[3.4.11 三轴速度与方向](#rouke-speed-mapping) | 按各轴上限将杆量换算为 35～525 的速度幅值，每档 35。偏航和俯仰可反向，横滚固定反向。 |
|  | &emsp;[3.4.12 停轴与回中](#rouke-gimbal-transactions) | 运动时以 20 Hz 合并发送三轴速度，松杆时停轴，按下 CH14 后结束速度控制并等待回中应答。 |
|  | &emsp;[3.4.13 Rouke 控制源码](#rouke-source-files) | 定位协议编解码、相机控制器、参数设置页、三轴遥控与设备校时的实现文件。 |
| **本地媒体** | **[3.5 截图、录像与图库](#media)** | 将两路视频保存为本地照片和录像，在 Android 上发布到系统图库。 |
|  | &emsp;[3.5.1 原片与本地文件](#media-sources) | 区分相机 SD 卡原片与 QGC 从 Video 1、Video 2 截取或录制的本地文件。 |
|  | &emsp;[3.5.2 格式与保存目录](#media-settings) | 配置本地保存开关、MKV／MOV／MP4 录像格式、平台存储目录和容量上限。 |
|  | &emsp;[3.5.3 截图尺寸与写入](#media-photos) | A8 优先采用有效卡录尺寸，Rouke 使用视频源尺寸，确定 JPEG 文件名后异步写入。 |
|  | &emsp;[3.5.4 录像分段与恢复](#media-recordings) | 跟踪两路录像的启停和文件写入完成状态，在断流恢复后创建新的录像分段。 |
|  | &emsp;[3.5.5 Android 图库发布](#media-publication) | 通过 MediaStore 或旧版媒体扫描发布文件，应用重启时恢复中断的发布任务。 |
|  | &emsp;[3.5.6 容量清理与源码](#media-cleanup) | 按平台筛选可清理录像，超出容量上限时从旧到新删除。源码表列出截图、录制和发布入口。 |
| **云台姿态** | **[3.6 云台控制权与偏航模式](#gimbal)** | 管理当前 MAVLink 云台的主控制权、回中和俯视动作，显示实际偏航模式。 |
|  | &emsp;[3.6.1 目标云台选择](#gimbal-target) | 顶部云台栏跟随活动飞行器的当前云台，Rouke 的回中按钮和 CH14 走载荷控制链路。 |
|  | &emsp;[3.6.2 控制权与命令参数](#gimbal-ownership) | 申请或释放主控制权，按回中、俯视、收起或模式切换动作设置命令参数。 |
|  | &emsp;[3.6.3 回中与俯视流程](#gimbal-actions) | CH10 和顶部 Center 按钮共用 MAVLink 姿态控制流程，依次处理控制权接管、按需预激活和动作确认。CH10 另行触发 1.0× 变倍。 |
|  | &emsp;[3.6.4 模式反馈与时效](#gimbal-feedback) | A8 通过 SIYI 查询运动模式，样本有效期为 6 秒。其他云台使用 MAVLink 姿态消息，样本有效期为 3.5 秒。 |
|  | &emsp;[3.6.5 偏航锁定与跟随](#gimbal-mode) | 发送 Lock 或 Follow 请求，接收命令应答，再回读云台当前的偏航模式。 |
|  | &emsp;[3.6.6 云台控制源码](#gimbal-source-files) | 定位顶部云台控件、姿态动作协调器、模式控制器和原生 MAVLink 云台接口。 |
| **遥控输入** | **[3.7 UniRC 遥控与图传](#unirc)** | Android 端通过 UniRC SDK 获取 16 路遥控输入，分发控制动作并监测图传质量。 |
|  | &emsp;[3.7.1 串口与蓝牙接入](#unirc-interfaces) | 选择 UART2 或蓝牙接口，随应用前后台状态管理连接，供通道订阅和图传查询共用。 |
|  | &emsp;[3.7.2 SDK 帧与订阅](#unirc-protocol) | 按 CRC16 校验报文，以 20 Hz 订阅通道数据，处理超时重连和退出时的停止订阅。 |
|  | &emsp;[3.7.3 CH1～CH16 映射](#channel-table) | 逐通道列出数组下标、有效范围、中位区、按钮阈值、首次解锁条件和动作输出。 |
|  | &emsp;[3.7.4 图传质量与状态](#unirc-video-link) | 解析 `0x44` 的有符号质量值，说明顶栏数字、信号格、颜色及样本有效期。 |
|  | &emsp;[3.7.5 遥控与图传源码](#unirc-source-files) | 定位串口和蓝牙接入、SDK 解析、通道动作分发、4G 转发及图传质量显示代码。 |
| **航向显示** | **[3.8 飞行器与云台双罗盘](#compass)** | 顶部罗盘显示云台相对地理北向的方位角，底部罗盘显示飞行器机头航向。 |
|  | &emsp;[3.8.1 罗盘显示条件](#compass-display) | 分别控制上下两条罗盘的显示，依据活动设备、数据有效性和视频全屏状态更新可见性。 |
|  | &emsp;[3.8.2 航向来源与时效](#compass-samples) | 按飞行器、组件和云台设备匹配姿态报文，依据来源优先级和样本有效期选择航向。 |
|  | &emsp;[3.8.3 方位角换算](#compass-reference) | 从云台四元数提取偏航角，按参考系标志、偏航差或机头航向换算地理方位角。 |
|  | &emsp;[3.8.4 刻度与跨北显示](#compass-scale) | 中央指针固定，刻度间隔为 45°。航向从 358° 转到 2° 时，刻度连续滚过正北。 |
|  | &emsp;[3.8.5 双罗盘源码](#compass-source-files) | 定位飞控航向接收、云台方位角计算、罗盘显隐和刻度绘制文件。 |
| **电源与燃料** | **[3.9 电池监测与燃料电池控制](#power)** | 显示电池和燃料状态，控制燃料电池启停，跟踪设备故障、告警与恢复过程。 |
|  | &emsp;[3.9.1 电源面板与数据源](#power-indicators) | 按工具栏图标和详情页字段列出电池、燃料、发电机与燃料电池的遥测来源。 |
|  | &emsp;[3.9.2 电池测量与低压分级](#power-battery) | 从 `BATTERY_STATUS`（ID 147）换算电压、电流和功率，按飞控低压参数显示电压档位。 |
|  | &emsp;[3.9.3 燃料余量与母线告警](#power-fuel) | 读取 `FUEL_STATUS`（ID 371）的燃料余量，按 `GENERATOR_STATUS`（ID 373）的母线电压触发或解除告警。 |
|  | &emsp;[3.9.4 启停与故障复位](#fcs-commands) | 按请求号匹配开机、停机、紧急停机和故障复位的回执，通过设备状态确认执行结果。 |
|  | &emsp;[3.9.5 故障监测与告警](#fcs-monitor) | 关联监测快照与状态事件，合并重复告警，按异常类型播报并标记恢复状态。 |
|  | &emsp;[3.9.6 机载电脑扩展遥测](#fcs-telemetry) | 通过 UDP 14602 查询或原生 MAVLink 链路接收温度、压力、电堆电压电流和 DCDC 状态。 |
|  | &emsp;[3.9.7 电源管理源码](#power-source-files) | 定位电源与燃料面板、燃料电池控制器、监测事件解析及母线告警代码。 |
| **距离感知** | **[3.10 十方向测距雷达](#radar)** | 汇总水平八向和上下方的距离，标记低于本地提示阈值的方向。 |
|  | &emsp;[3.10.1 距离接收与显示](#radar-input) | 将 `DISTANCE_SENSOR`（ID 132）的厘米值转换为米，任一方向有有效距离时显示雷达入口。 |
|  | &emsp;[3.10.2 传感器方向映射](#radar-directions) | 按传感器朝向枚举更新对应方向的距离，同一方向保留最新上报值。 |
|  | &emsp;[3.10.3 近距阈值与告警](#radar-alerts) | 默认阈值为 5.0 m。距离低于阈值时对应方向标红，工具栏图标以 800 ms 为周期闪烁。 |
|  | &emsp;[3.10.4 测距雷达源码](#radar-source-files) | 定位测距消息解析、方向数据绑定、提示阈值编辑和工具栏告警显示代码。 |
| **通信链路** | **[3.11 local／4G 与飞控连接](#comms)** | 切换飞控通信链路并同步 A8 视频地址，管理 4G 遥控转发、初始化资源和 USB 串口。 |
|  | &emsp;[3.11.1 通信地址与手动连接](#link-endpoints) | 配置 Local UDP 和 4G TCP 对端，查看飞控连接状态，断开当前链路或从左上角连接 Local，核对 A8 Mini 视频地址。 |
|  | &emsp;[3.11.2 弱信号提示与双向切换](#link-routing) | 通过手动选择或弱信号确认建立新链路。先验证目标飞控心跳，再断开原数传，切换 A8 Mini 视频。 |
|  | &emsp;[3.11.3 4G 遥控转发](#cellular-override) | 用 `RC_CHANNELS_OVERRIDE`（ID 70）按 5、10、20 或 50 Hz 转发 16 路输入。样本满 350 ms 后停止转发，链路可写时释放通道。 |
|  | &emsp;[3.11.4 连接进度与资源缓存](#component-metadata) | 列出九个初始化阶段、事件元数据 CRC 校验、翻译文件缓存与强制联网更新开关的行为。 |
|  | &emsp;[3.11.5 Android USB 串口](#android-usb) | 通过 USB Host 枚举设备、匹配驱动并申请权限，处理串口收发、关闭和重新打开。 |
| **飞控集成** | **[3.12 PX4 固件插件](#px4)** | 通过自定义固件插件配置可选飞行模式、设备设置页面、工具栏和参数默认值。 |
|  | &emsp;[3.12.1 插件创建与复用](#px4-plugin) | 固件工厂按飞控类型选择并复用 PX4 固件插件，为每架飞行器单独创建自动驾驶插件。 |
|  | &emsp;[3.12.2 飞行模式与设备页](#px4-modes) | 列出 Hold、Mission、Return 的模式编码，以及普通和高级设置页面的组件顺序。 |
|  | &emsp;[3.12.3 工具栏与参数元数据](#px4-indicators) | 调整工具栏指示器、云台能力和低压参数默认值，记录 `SYSTEM_TIME`（ID 2）的发送信息。 |
| **应用设置** | **[3.13 配置同步与界面适配](#settings)** | 管理共享设置的存储与跨页面编辑，根据屏幕尺寸调整布局，按应用语言加载翻译。 |
|  | &emsp;[3.13.1 设置定义与持久化](#settings-storage) | 从 JSON 读取类型、默认值和范围，按需创建 SettingsFact 并通过 QSettings 保存修改。 |
|  | &emsp;[3.13.2 多入口编辑与同步](#settings-editing) | 同步两路视频地址和云台速度上限，区分编辑草稿与设备确认值，迁移云台及蓝牙地址。 |
|  | &emsp;[3.13.3 布局与字号适配](#settings-layout) | 根据屏幕宽度和字体尺寸调整设置页布局、控件间距与 CH1～CH16 通道网格列数。 |
|  | &emsp;[3.13.4 界面与飞控翻译](#settings-translation) | 区分 C++、QML、设置项 JSON 和飞控元数据的翻译来源及加载时机。 |

[工程目录与对象生命周期](#architecture) · [QML 页面覆盖与 Android 打包](#qml-integration) · [构建、测试与日志采集](#verification)

---

<a id="progress"></a>

## 1. 从用户操作到设备反馈

**飞行视图的数据流。** `CustomPlugin` 创建各模块的业务对象并通过 `QGroundControl.corePlugin` 暴露给 QML。界面把操作交给对应的控制器，控制器根据设备回包更新属性。遥控输入和视频接收各自运行，最终在飞行视图汇合。

| 操作或数据源 | 处理路径 | 可观察的结果 |
|---|---|---|
| 连接飞控 | `LinkManager` 建立链路，`MAVLinkProtocol` 解析报文，`MultiVehicleManager` 依据心跳管理 `Vehicle` | 活动车辆提供飞行模式、任务、姿态、电源与测距数据。PX4 插件提供对应的飞行模式与设备设置页 |
| 操作 A8 Mini | `GimbalControlManager` 经 `SiyiSdk` 发送 UDP 命令 | SDK 返回设备状态、倍率、卡录能力及录像状态，控制栏据此更新 |
| 操作 Rouke | `RoukeControlManager` 将请求交给 `RoukePayloadController`，通过 `VK_PAYLOAD_DATA_RELAY`（ID 53022）传输设备命令 | 控制器按设备、命令和当前请求匹配回执。参数页分别呈现编辑值与设备确认值 |
| 操作遥控器 | Android `UniRcChannelController` 解析 SDK 通道帧，分发给相机、云台和 4G 控制模块 | 相机与云台按通道阈值执行动作。4G 控制路由就绪时，原始通道值另送飞控 |
| 接收视频和保存媒体 | 两个 `VideoReceiver` 分别接收和解码。显示分支提供画面与截图，录像分支将压缩码流封装到文件 | PIP 改变主辅画面位置。相机卡录由设备执行，QGC 本地文件由对应视频通道生成 |
| 加载三维场景 | `Viewer3D` 选择本地 Quick 3D 场景或 Google 在线地图。本地场景将车辆和任务坐标换算到同一个参考系 | 车辆位置与姿态随遥测更新，任务项变化时重建航点和航段 |

<a href="docs/assets/custom-development/diagrams/01-product-dataflow.svg"><img src="docs/assets/custom-development/diagrams/01-product-dataflow.svg" alt="产品控制、设备通信与视频显示总览" width="50%" /></a>

---

<a id="architecture"></a>

## 2. 架构与集成

<a id="custom-file-tree"></a>

### 2.1 模块目录与分层

```text
custom/
├─ CMakeLists.txt                    源码／QML 模块／平台 overlay／测试目标
├─ cmake/CustomOverrides.cmake       产品名、依赖提交、构建开关
├─ custom.qrc                       QRC alias、页面覆盖、JSON 和模型资源
├─ src/
│  ├─ CustomPlugin.*                对象创建、信号绑定、QML 接口和退出清理
│  ├─ Viewer3D/                     三维后端、配准、导入和场景
│  ├─ VideoManager/                 第二路视频、解码格式和恢复策略
│  ├─ Gimbal/                       A8／Rouke 协议、动作、参数、媒体和姿态
│  ├─ Android/                      UniRC 协议／串口／蓝牙、媒体 JNI
│  ├─ Comms/                        local UDP、4G TCP 连接与 RC_CHANNELS_OVERRIDE（ID 70）遥控转发
│  ├─ FuelCellController/           FCS 控制请求和状态数据
│  ├─ FuelCellMonitor/              监测快照、事件和告警过程
│  ├─ FuelCellTelemetry/            机载电脑 UDP 扩展遥测
│  ├─ Settings/                     本地 Fact 配置和迁移
│  ├─ Vehicle/ComponentInformation/ 组件元数据请求、资源标识与缓存索引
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
| Policy | 无设备 I/O 的映射公式、阈值、状态转换 | `UniRcChannelPolicy`、`UniRcOverridePolicy` |
| Protocol／SDK | 消息字段、字节序、CRC、分片及收发 | `RoukeProtocol`、`SiyiSdk`、`UniRcProtocol` |
| Provider／FactGroup | 遥测有效性、单位及参考系转换、供 QML 绑定的值 | `GimbalAzimuthProvider`、原生 Vehicle FactGroup |
| 平台适配 | JNI、POSIX 串口、GStreamer／MediaCodec、USB Host | `AndroidMediaLibrary`、`UniRcSerialPort` |

**本地设置与设备参数。** 两个页面修改同一项云台速度上限时，都写入同一个 `Fact`。`SettingsGroup` 将值保存到本地，下一帧遥控输入按新上限换算。相机 ISO 由设备保存，控制器写入后再读取实际感光度。

**页面与后台任务。** QML 管理展开状态和编辑草稿，C++ 对象持有套接字、计时器和待确认命令。收起相机栏会关闭临时菜单，设备收包、自动校时和正在进行的录像仍由后端管理。

### 2.2 构建接入与对象生命周期

**构建顺序。** 根目录 [CMakeLists.txt](CMakeLists.txt) 先加载 `CustomOptions`，检测到产品目录后加载 `CustomOverrides`。`add_subdirectory(custom)` 在 `add_subdirectory(src)` 之前执行，产品目录据此注册 QML 模块、选择复用的原生源文件，并将产品实现加入应用目标。

**同名实现的选择。** `custom/CMakeLists.txt` 将原生 `UDPLink.cc`、`TCPLink.cc`、`QGCFileDownload.cc`、`QGCCachedFileDownload.cc`、`ComponentInformationManager.cc`、`ComponentInformationCache.cc` 标记为 `HEADER_FILE_ONLY`。应用使用原生头文件与元对象声明，编译 `custom/src/` 下对应的六个实现。

| 构建入口 | 具体作用 |
|---|---|
| [CustomOverrides.cmake](custom/cmake/CustomOverrides.cmake) | 配置应用名称、PX4 固件工厂、MAVLink 依赖提交和测试开关 |
| [custom/CMakeLists.txt](custom/CMakeLists.txt) | `CUSTOMHEADER/CUSTOMCLASS`、源码收集、库依赖、QML 类型、Android overlay 及专项测试 |
| `Custom.Widgets`／`Custom.FlightDisplay` | 声明产品公共控件、PIP、相机选择器、相机按钮与图标等 QML 类型 |
| [custom.qrc](custom/custom.qrc) | 原生路径覆盖 alias、Settings JSON、图标、字体和三维资源 |
| `Custom.FuelCell` | `FuelCellTelemetry` 由 QML 创建，`FuelCellTelemetrySettings` 注册为单例。`FuelCellControllerManager` 通过 `corePlugin.fuelCellController` 访问 |

**应用启动与退出。** [CustomPlugin.cc](custom/src/CustomPlugin.cc) 中的 `_ensure…()` 方法按依赖顺序创建对象。`init()` 与属性访问器共用这些实例。

| 执行时机 | 调用入口 | 实现与结果 |
|---|---|---|
| 读取连接配置前 | `init()` → `DefaultCommunicationLinkInstaller::removeLegacyDefault()` | 首次启动时清理旧版自动写入的 `local` 配置。飞行视图的两组数传地址由 [FlyViewLinkController](#link-endpoints) 单独保存 |
| 初始化业务对象 | `init()` → `_ensure…()` | 加载翻译，注册三维与燃料电池类型，创建设置、相机、云台、视频和链路对象。Android 另建 `UniRcChannelController` |
| 绑定模块信号 | `_ensureGimbalModeController()`、`_ensureFlyViewLinkController()` | 姿态动作开始时取消待处理的模式请求。链路变更前清除旧遥控路由，确认新目标后更新转发对象 |
| 设置视频策略 | `AndroidVideoDecoderPolicy::apply()`、`GimbalVideoStreamSupport::installA8MiniDefaults()` | 根据硬解开关配置 GStreamer 解码优先级，按配置版本初始化 A8 视频参数 |
| 加载 QML | `createQmlApplicationEngine()` | 安装 `CustomOverrideInterceptor`，按资源路径选择产品页面 |
| 创建视频显示端 | `createVideoSink()` | 按接收器归属绑定 A8 或 Rouke 的显示项、录像回调和分辨率探针 |
| 退出应用 | `aboutToQuit`、`cleanup()` | 停止燃料电池事务和遥控转发，释放链路，收尾本地媒体，解除消息观察、资源拦截和翻译注册 |

<a id="qml-integration"></a>

### 2.3 QML 路径覆盖与 Android 平台包

**页面替换。** `CustomOverrideInterceptor::intercept()` 处理 `qrc:` 下的 QML、JavaScript、`qmldir` 和资源 URL。它先在原路径前加 `/Custom`，再把 `/qt/qml/` 或 `/QGroundControl/` 起始的路径映射到 `/Custom/qml/` 下。匹配到资源时返回新的 URL，其余路径沿用原 URL。

**类型注册。** `custom.qrc` 的别名决定文件能从哪个 URL 加载。页面中直接使用的 `CameraPayloadSelector` 等组件还要列入 `Custom.FlightDisplay` 模块的 QML 文件清单，并由调用页面导入该模块。

| 页面接入项 | 飞行视图设置页示例 |
|---|---|
| 源文件 | `custom/src/UI/AppSettings/FlyViewSettings.qml` |
| QRC prefix | `/Custom/qml` |
| QRC alias | `QGroundControl/AppSettings/FlyViewSettings.qml` |
| 最终加载 URL | `qrc:/Custom/qml/QGroundControl/AppSettings/FlyViewSettings.qml` |

**Android overlay。** CMake 将根 `android/` 模板复制到构建目录，再按路径叠加 `custom/android/`，生成 Android 包源。

| 文件／接口 | 实现能力 |
|---|---|
| [QGCUsbSerialManager.java](custom/android/src/org/mavlink/qgroundcontrol/QGCUsbSerialManager.java) | USB 发现、授权、串口打开、异步 I/O 与 native 回调 |
| [QGCCustomMediaLibrary.java](custom/android/src/org/mavlink/qgroundcontrol/QGCCustomMediaLibrary.java) | MediaStore 公共媒体发布、待完成条目恢复及容量管理 |
| [AndroidMediaLibrary.cc](custom/src/Android/AndroidMediaLibrary.cc) | C++ 与 Java 媒体服务的 JNI 桥接 |
| [UniRcSerialPort.cc](custom/src/Android/UniRcSerialPort.cc) | `/dev/ttyHS2` 的 POSIX 非阻塞串口与 Qt 事件循环接入 |

### 2.4 原生接口与产品状态

| 原生接口 | custom 使用方式 |
|---|---|
| `LinkManager`／`LinkInterface`／`MAVLinkProtocol` | `LinkManager` 维护连接，`MAVLinkProtocol` 解析帧，`MultiVehicleManager` 处理心跳并创建车辆对象 |
| `Vehicle`／`VehicleLinkManager`／`FirmwarePlugin` | 活动目标、飞行模式映射、主链路、协议命令与状态反馈 |
| `Vehicle::fuelCellEventReceived`／`addFuelCellMessage()`、`MainWindow.qml::syncFuelCellAlerts()` | 燃料电池 `EVENT`（ID 410）分发、消息列表和 UI 告警同步 |
| `VideoManager`／`VideoReceiver`／`GstVideoReceiver` | 主路生命周期、统一 receiver 状态、GStreamer 播放与录制支路 |
| `ParameterManager`／`Fact`／`SettingsGroup` | `ParameterManager` 读写飞控参数，`SettingsGroup` 管理本地配置。两者都用 `Fact` 提供类型、单位和变更通知 |
| `ComponentInformationManager`／文件下载器 | 飞控资源身份、事件说明、翻译上下文与持久缓存 |
| `QmlObjectListModel`／`PlanMasterController` | 多车辆、任务项及三维场景对象绑定 |

**界面状态的判定。** 控制栏分别读取视频、控制协议和设备回执。以 Rouke 为例，播放画面由 RTSP 管线提供，操作按钮依据载荷通信状态启用，设备校时还会分别跟踪机载电脑和载荷的心跳。

| 界面或业务状态 | 判定依据 | 对应模块 |
|---|---|---|
| 视频可布局、已出画 | `hasVideo` 决定是否创建视频窗。`sinkFrameReceived` 表示解码帧已到显示端 | [双视频和 PIP](#video) |
| A8 SDK 在线 | 最近 8 s 内收到有效的 SIYI `0x0A` 相机状态应答。触控与 CH9 变倍还检查视频会话和倍率上限 | [A8 控制](#a8-connection) |
| Rouke 可发送、载荷有响应 | `controlAvailable` 表示 UDP 套接字与目标配置可用。来自 `psdk` 的有效业务帧刷新载荷响应计时器 | [Rouke 控制和校时](#rouke) |
| 遥控通道有效 | `0x42` 报文提供通道样本，各动作策略按通道范围和样本时效判定 | [UniRC 通道](#unirc) |
| 4G 飞控控制就绪 | 当前链路的飞控心跳、目标系统和组件号、活动 `Vehicle` 的链路归属共同确定发送对象 | [链路切换](#comms) |
| 燃料电池设备可用 | 控制器收到有效期内的状态报文并确认 CAN 连接状态为 1 | [电源及燃料电池](#power) |

---

<a id="modules"></a>

## 3. 功能模块与参数

---

<a id="viewer3d"></a>

### 3.1 Viewer3D 三维飞行视图

<a id="scene-sources"></a>

#### 3.1.1 功能组成与地图源选择

**入口与地图源。** 在“应用设置 → 飞行视图 → 3D View”启用三维视图，点击飞行工具条的“3D View”打开场景。`Viewer3D.qml` 先判断 Google 开关，再由 `Viewer3DModel.qml` 选择本地地图源。

| 选择条件 | 场景实现 | 显示内容 |
|---|---|---|
| `useGoogle3DMapSource=true` | `Google3DMapView.qml` 在 Qt WebEngine 中加载 Google Maps JavaScript 页面。构建缺少 `WebEngineQuick` 时加载 `Google3DMapUnavailable.qml` | 在线三维底图，中心取活动车辆的有效坐标，其次取二维地图中心 |
| Google 关闭且 `useExternal3DMapSource=true` | `External3DMap.qml` 加载模型，根据 WGS84 原点、模型单位与北向配准 | 外部模型、飞行器、任务点和航段 |
| 两个开关均关闭 | `OsmParser` 解析建筑，`CityMapGeometry` 提交网格，地表组件拼接所选地图源的瓦片 | 本地 OSM 建筑、地表纹理、飞行器、任务点和航段 |

<a href="docs/assets/custom-development/diagrams/02-viewer3d-loading.svg"><img src="docs/assets/custom-development/diagrams/02-viewer3d-loading.svg" alt="Viewer3D 地图源选择与场景生成" width="50%" /></a>

<a id="scene-loading"></a>

#### 3.1.2 加载流程、对象与生命周期

**打开视图。** `open()` 激活管理器 Loader。`CustomViewer3DManager` 创建 `Viewer3DQmlBackend` 和 `OsmParser`。场景与管理器均处于 `Loader.Ready` 后，`_bindLoadedView()` 将管理器交给场景。`close()` 隐藏页面，关闭 `enabled` 开关还会停用管理器 Loader。

**OSM 建筑与地表。** `CityMapGeometry::loadOsmMap()` 调用 `OsmParser::parseOsmFile()`，原生 `OsmParserThread` 在线程中解析文件。地图变化或层高变化时，`updateViewer()` 调用 `buildingToMesh()`，将建筑轮廓和内孔三角化，生成屋顶、底面和墙面。建筑高度先取正的 `height`，再取正的 `levels × buildingLevelHeight`，两者均缺失时跳过该建筑。`Viewer3DTerrainTexture` 拼接瓦片，`Viewer3DTerrainGeometry` 按地图边界和瓦片数量生成地表顶点、法线和纹理坐标。

**外部模型导入。** `External3DMapManager::importModelFile()` 按扩展名选择加载方式。最终文件路径写入 `external3DMapFilePath`，由 `External3DMap.qml` 监听并加载。

| 输入文件 | 处理方法 | 加载对象 |
|---|---|---|
| OBJ、glTF、GLB | 直接保存绝对路径。OBJ 的材质文件和纹理按相对路径引用 | `RuntimeLoader` |
| Quick 3D QML | 直接保存 QML 文件路径 | `Loader3D` |
| FBX、DAE、STL、PLY | `_startBalsamConversion()` 启动单个 Balsam 进程，`_completeBalsamConversion()` 在转换成功后定位生成的 QML | `Loader3D` |

Balsam 依次从 `QGC_VIEWER3D_BALSAM`、应用目录、Qt Kit 的 `bin` 目录和系统 `PATH` 查找。输出保存在应用数据目录的 `Viewer3DExternalMaps/<模型名>_<路径哈希>/`，哈希取源文件绝对路径 SHA-1 的前 10 个十六进制字符。设置页通过 `importingChanged` 和 `lastImportStatusChanged` 更新进度与结果。

**Google 在线地图。** 页面在 API Key 和中心坐标均有效时加载。`reloadGoogle3DMap()` 用 150 ms 单次定时器合并打开页面、切换车辆和修改密钥等事件。密钥与保留七位小数的中心经纬度共同组成页面标识，标识相同时复用当前页面。

**车辆与任务。** 本地场景为每架飞行器创建 `Viewer3DVehicleItems`。`DroneModelDjiF450` 绑定车辆位置和姿态。`addMissionItemsToListModel()` 生成任务标记，`addSegmentToMissionPathModel()` 单独生成航段。任务集合或参考点改变时重建两组图元。含返航指令的任务还会响应 Home 位置变化。

| 任务命令 | 命令编号 | 三维标记与连线规则 |
|---|---|---|
| `MAV_CMD_NAV_TAKEOFF` | 22 | 显示 T。起飞项作为后续航段的起点 |
| `MAV_CMD_NAV_WAYPOINT` | 16 | 显示 W。从上一有效航段起点连橙色线到该点，并更新下一段起点 |
| `MAV_CMD_NAV_RETURN_TO_LAUNCH` | 20 | 显示 L。返航段优先取 Home 的水平位置，沿用前一段起点高度，线段为红色 |
| `MAV_CMD_DO_SET_ROI_LOCATION` | 195 | 显示兴趣点 R，航段起点保持原值 |
| `MAV_CMD_DO_SET_ROI` | 201 | 显示兴趣点 R，航段起点保持原值 |

<a id="scene-settings"></a>

#### 3.1.3 设置键、默认值和单位

**设置分组。** `Viewer3DSettings` 使用 `Viewer3D` 组，字段定义见 [Viewer3D.SettingsGroup.json](custom/src/Viewer3D/Viewer3D.SettingsGroup.json)。

| Fact 键 | 类型／默认值 | 单位与具体用途 |
|---|---|---|
| `enabled` | bool／false | 开启三维入口及其 Manager |
| `useGoogle3DMapSource` | bool／false | Google 在线地图优先选择开关 |
| `google3DMapsApiKey` | string／空 | 页面调用 Google Maps JavaScript API 的密钥 |
| `useExternal3DMapSource` | bool／false | 外部模型地图选择开关 |
| `external3DMapFilePath` | string／`Please select an external 3D model file` | 导入后的 OBJ/glTF/GLB 或 Quick3D QML 路径 |
| `external3DMapOriginLatitude` | double／0 | WGS84 纬度，deg，合法地理纬度为 −90～90 |
| `external3DMapOriginLongitude` | double／0 | WGS84 经度，deg，合法地理经度为 −180～180 |
| `external3DMapOriginAltitude` | double／0 | 模型原点 AMSL 海拔，m |
| `external3DMapUnitToMeters` | double／0.01 | m/unit。厘米制模型为 0.01，米制模型为 1 |
| `external3DMapScale` | double／1 | 模型单位换算后的附加比例，无量纲 |
| `external3DMapYaw` | double／0 | deg，绕场景 Z 轴旋转。0° 对应模型 +X 向东、+Y 向北 |
| `osmFilePath` | string／`Please select an OSM file` | 本地 OSM 数据文件 |
| `buildingLevelHeight` | double／3 | m，用于 `levels` 层数到建筑高度的换算 |
| `altitudeBias` | double／0 | m，统一作用于飞机、航点、航段的显示高度偏移 |

<a id="scene-coordinates"></a>

#### 3.1.4 ENU 坐标、场景尺度与高度换算

**水平坐标。** `GeoCoordinateType` 将 WGS84 坐标换算到局部东、北、天坐标系（ENU）。外部模型模式优先取通过 `QGeoCoordinate::isValid()` 校验的模型原点，`(0°, 0°)` 也是有效坐标。OSM 模式恢复地图参考点时排除 `(0°, 0°)`。尚无地图参考点时，后端用首个经度与纬度均非零的车辆位置建立临时参考点，参考海拔设为 0 m。

**比例与海拔。** 本地场景每米对应 10 个场景单位。米制模型的 `unitToMeters` 取 1，厘米制模型取 0.01。模型原点海拔为 100 m、车辆海拔为 120 m、偏移为 0 m 时，车辆在模型原点上方 20 m，对应场景 Z 坐标 200。

| 计算对象 | 计算式 | 输入含义 |
|---|---|---|
| 模型场景缩放 | `max(0.000001, unitToMeters) × max(0.000001, userScale) × 10` | `unitToMeters` 将建模单位转换为米，`userScale` 为附加比例 |
| 外部模型车辆高度 | `(vehicleAMSL − originAMSL + altitudeBias) × 10` | 飞控绝对海拔减去模型原点绝对海拔 |
| 外部模型任务高度 | `(amslEntryAlt − originAMSL + altitudeBias) × 10` | 任务入口绝对海拔与同一模型原点配准 |
| 北向校正 | `georeferencedModelRoot.eulerRotation.z = external3DMapYaw` | 地图几何旋转，车辆与任务继续由 ENU 数据驱动 |

**高度取值顺序。** 外部模型模式优先使用表中的绝对海拔差。车辆缺少绝对海拔时取 `altitudeRelative.value`，任务项缺少入口海拔时取 `altitude.value`。OSM 模式直接使用这两个值。取值为 NaN 时按 0 m 处理，最后统一加 `altitudeBias` 并换算成场景单位。

**仓库模型样例。** [ExternalWGS84_UE5_MapSample](custom/src/Viewer3D/ExternalWGS84_UE5_MapSample/README.md) 使用米制 ENU，原点为 `37.4456°，−122.1616°，9.0 m AMSL`，单位比例和附加比例均为 1，yaw 和高度偏移均为 0。导入参数见 [qgc_viewer3d_import_settings.json](custom/src/Viewer3D/ExternalWGS84_UE5_MapSample/qgc_viewer3d_import_settings.json)。

<a id="scene-source-files"></a>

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

### 3.2 双路 RTSP 视频、PIP 主辅画面与 Android 硬件解码

<a id="video-receivers"></a>

#### 3.2.1 视频接收、显示和本地媒体归属

**两路接收器。** `VideoManager` 管理 Video 1，`DualVideoManager` 管理 Video 2。每路接收器将网络数据解包为压缩视频，录像分支把压缩数据写入容器，显示分支解码后送到 Qt 视频项。截图从对应的显示画面生成。文件命名、分段和图库发布见[本地媒体](#media)。

**相机与视频的绑定。** `CustomPlugin::createVideoSink()` 通过接收器的父对象识别第二路，将它绑定到 Rouke。原生主路的非热成像接收器绑定到 A8 Mini。`PulledVideoResolutionProbe` 分别把协商出的分辨率交给对应的媒体模块。切换 PIP 主画面时，显示位置和相机栏选择随之改变，每路的录像和截图仍归原相机管理。

<a href="docs/assets/custom-development/diagrams/03-dual-video-pip.svg"><img src="docs/assets/custom-development/diagrams/03-dual-video-pip.svg" alt="双路视频接收、媒体归属与 PIP 联动" width="50%" /></a>

<a id="video-settings"></a>

#### 3.2.2 两路地址、配置生效与接收器启停

**地址设置。** [应用设置 → 视频](custom/src/UI/AppSettings/VideoSettings.qml) 在视频源为 RTSP 且未启用视频自动配置时显示地址输入区。[飞行视图右侧设置 → 视频](custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml) 绑定同一组 `settingsManager.videoSettings.rtspUrl` 和 `corePlugin.videoCustomSettings.secondaryRtspUrl`。快捷设置在编辑结束、切页或关闭时去掉首尾空白并提交修改。Fact 保存地址后，另一页面和接收器同步更新。[切换通信链路](#comms)时，收到新数传链路的有效飞控心跳后才更新第一路地址。手动断开数传时，两路 RTSP 地址与播放开关均保持原值。

| 地址与配置键 | local 天空端链路 | 4G 链路 |
|---|---|---|
| A8 Mini · `Video/rtspUrl` | `rtsp://192.168.144.25:8554/main.264` | `rtsp://119.45.168.211:52154/main.264` |
| Rouke · `Video/secondaryRtspUrl` | 默认地址 `rtsp://192.168.144.100:8554/live`，留空关闭第二路 | 保持 `Video/secondaryRtspUrl` 的当前值 |

**启动配置。** `GimbalVideoStreamSupport::installA8MiniDefaults()` 在支持 RTSP 且 `GimbalControl/a8MiniVideoDefaultsVersion` 小于 4 时运行。视频源为空、已禁用或处于无视频状态时设为 RTSP。第一路地址为空或等于 `rtspt://192.168.144.25:8554/main.264` 时写入 A8 Mini 的 local 地址。第一路使用该 local 地址时，程序按下表初始化超时和低延迟设置。

| 设置项 | 生效条件和处理 |
|---|---|
| `Video/rtspTimeout` | 初始化时将低于 20 s 的值调到 20 s。接收器使用保存值判断源超时，首帧时限在此基础上计算 |
| `Video/lowLatencyMode` | Android 尚未保存该键时设为 `true`。用户修改后按原暂停状态重建管线 |
| `GimbalControl/mavlinkAutoVideoStream` | 默认 `false`。`shouldFilterMavlinkMessage()` 过滤 `VIDEO_STREAM_INFORMATION`（ID 269），由视频设置指定源。更改开关后重启生效 |
| `GimbalControl/forceAndroidH265HardwareDecoder` | 默认 `true`。应用启动时为 Android GStreamer 的 H.264 和 H.265 两种编码设置厂商硬解优先级。关闭后沿用 GStreamer 的解码器选择顺序 |
| GStreamer 网络代理 | `configureGStreamerNetworkPolicy()` 将 `GIO_USE_PROXY_RESOLVER` 设为 `dummy`，RTSP 直连设备。环境变量 `QGC_GST_USE_SYSTEM_PROXY` 取 `1`、`true`、`yes` 或 `on` 时沿用系统代理配置 |

**第二路地址迁移。** `Video/secondaryRtspUrl` 缺失时，`VideoCustomSettings` 导入 `GimbalControl/mt11RtspUrl` 中保存的地址。导入时及 `Video/roukeRtspMigrationVersion` 小于 1 时，将 `rtsp://192.168.144.25:8554/video1` 和 `rtsp://192.168.144.24:8554/video1` 替换为 `rtsp://192.168.144.100:8554/live`，保留自定义地址和显式空值。版本检查完成后写入标记 1。

**第二路启停。** [DualVideoManager](custom/src/VideoManager/DualVideoManager.cc) 先检查视频源和地址，再等待窗口提供渲染资源。`hasVideo` 表示该通道可以参与布局，`sinkFrameReceived` 表示显示端已取得图像。

| 阶段 | 入口 | 状态变化 |
|---|---|---|
| 确认视频源 | `_refreshSettings()`、`setPrimaryVideoReceiver()` | 主视频源选为 RTSP，`streamEnabled` 开启，第二路地址非空。去重时比较主路配置、启动中、运行中和释放中的 URI，主路停止后保留该地址 1 s |
| 初始化窗口 | `initVideoItem()`、`_ensureReceiver()` | 保存窗口和视频项，创建接收器与显示端，连接启停、尺寸、录像及错误信号 |
| 初始化渲染 | `_scheduleRenderInitialization()`、`_finishRenderInitialization()` | 在窗口渲染阶段完成图形资源初始化，再回到 GUI 线程应用配置 |
| 启动或换源 | `_applyDesiredState()`、`_requestStop()` | 换源时先停止旧会话，收到停止完成通知后按新地址和暂停状态决定是否启动 |
| 释放视频对象 | `videoObjectsAboutToBeReleased`、`videoObjectsReleased` | Rouke 先停止本地媒体会话并解绑接收器和显示端，释放完成后由 `finalizeDetachedLocalMedia()` 完成文件处理 |

<a id="android-codecs"></a>

#### 3.2.3 A8 Mini、Rouke 实测码流与新载荷硬解条件

**编码名称。** H.264 的英文名是 Advanced Video Coding，缩写 **AVC**。H.265 的英文名是 High Efficiency Video Coding，缩写 **HEVC**。[Android 视频格式表](https://developer.android.com/media/platform/supported-formats)按这两种编码分别列出解码能力。

**码流格式。** GStreamer 用 CAPS 描述相邻模块间的数据格式。以 Rouke 为例，`video/x-h264` 表示 H.264 编码，`stream-format=avc` 表示用长度前缀分隔压缩数据单元（NAL），`alignment=au` 表示每个缓冲区包含一个完整访问单元（AU）。解析器把 NAL 的长度前缀换成 Annex B 起始码后，`stream-format` 变为 `byte-stream`，图像仍采用 H.264 编码。

**两路实测对比。** Standard-10inch_A2 遥控器运行 Android 13（API 33），通过局域网同时播放两路 RTSP 视频。A8 Mini 的 `main.264` 是 RTSP 路径名。该会话的 SDP 声明 `H265`，解析器也识别出 `video/x-h265`。

| 处理阶段 | Video 1 · A8 Mini | Video 2 · Rouke |
|---|---|---|
| 编码标准 | **H.265（HEVC）** | **H.264（AVC）** |
| 分辨率与帧率 | **1920 × 1080，25 帧/秒** | **1280 × 720，30 帧/秒** |
| 编码规格 | Main Profile，Main Tier，Level 4，8 bit，4:2:0 | High Profile，Level 3.1 |
| 网络传输 | RTSP 建立会话，RTP 通过 UDP 单播传送 H.265 | RTSP 建立会话，RTP 通过 UDP 单播传送 H.264 |
| RTP CAPS | `application/x-rtp, media=video, encoding-name=H265, clock-rate=90000, payload=96` | `application/x-rtp, media=video, encoding-name=H264, clock-rate=90000, payload=96` |
| 解包、解析后的压缩 CAPS | `video/x-h265, stream-format=hvc1, alignment=au` | `video/x-h264, stream-format=avc, alignment=au` |
| QGC 硬解适配器与解析器 | `qgcandroidh265hwdec` → `h265parse` | `qgcandroidh264hwdec` → `h264parse` |
| 送往解码器的 CAPS | `video/x-h265, stream-format=byte-stream, alignment=au, parsed=true` | `video/x-h264, stream-format=byte-stream, alignment=au, parsed=true` |
| Android MIME 类型 | `video/hevc` | `video/avc` |
| 实际 MediaCodec 组件 | `OMX.qcom.video.decoder.hevc` | `OMX.qcom.video.decoder.avc` |
| `androidmedia` 解码器工厂 | `amcviddec-omxqcomvideodecoderhevc` | `amcviddec-omxqcomvideodecoderavc` |
| 解码输出 CAPS | `video/x-raw(memory:GLMemory), format=RGBA, texture-target=external-oes, framerate=25/1` | `video/x-raw(memory:GLMemory), format=RGBA, texture-target=external-oes, framerate=30/1` |
| 压缩 CAPS、组件名、解码首帧、显示首帧的日志行号 | 1508、1553、3858～3859、3862 | 1730、1777、1803、1805 |

实测记录来自 `rouke-diagnostics-20261113-153903-xCnynk.tar.gz` 内的 `device/logcat.txt`。`clock-rate=90000` 表示每秒 90 000 个 RTP 时钟计数，`payload=96` 是各自会话分配的动态负载类型号。帧率取解码输出的 `framerate`。

<a href="docs/assets/custom-development/diagrams/04-android-hardware-decode.svg"><img src="docs/assets/custom-development/diagrams/04-android-hardware-decode.svg" alt="A8 与 Rouke 的 Android 硬件解码路径" width="50%" /></a>

**4G 下的 A8 Mini 视频。** 从已连接的 local 切到 4G 时，[通信控制器](#link-routing)在 4G TCP 连接（默认端口 `62154`）收到目标飞控心跳后更新第一路 RTSP 地址。`rtspsrc` 独立连接 `119.45.168.211:52154`，建立 TCP 控制连接后通过 `DESCRIBE` 获取 SDP，按视频轨的 `encoding-name` 识别 H.264 或 H.265。`SETUP` 成功应答的 `Transport` 字段给出 RTP 实际传输方式。UDP 单播使用协商的端口接收 RTP 和 RTCP，TCP 交织传输使用 RTSP 连接中的 `interleaved` 通道。

**RTP 抖动缓冲。** [FpvRtspProfile.h](custom/src/VideoManager/FpvRtspProfile.h) 统一定义 A8 Mini 的两条地址。接收器每次创建 `rtspsrc` 时，[CustomRtspSource::configure()](custom/src/VideoManager/VideoReceiver/GStreamer/CustomRtspSource.h) 在管线开始播放前按本次 URI 设置 `latency`。抖动缓冲给乱序和晚到的 RTP 包留出等待时间。增大缓冲可能增加画面延迟。

| 拉流地址 | 抖动缓冲 | 生效时机 |
|---|---:|---|
| `rtsp://119.45.168.211:52154/main.264` | **200 ms** | 在通信页选择 4G 或确认弱信号提示并切换成功、手动填写该地址、同一地址断流重连 |
| `rtsp://192.168.144.25:8554/main.264` | **25 ms** | local 启动、从 4G 切回 local、本地流重连 |
| Rouke `rtsp://192.168.144.100:8554/live` 和其他 RTSP 地址 | **25 ms** | 每条管线单独使用接收器默认值 |

**云端视频进入硬解的条件。** `PLAY` 成功后，接收器将收到的 RTP 视频解包，`parsebin` 输出压缩视频帧。local 和 4G 均按本次会话的压缩 CAPS 选择 Android 适配器。判定 4G 视频能否硬解时，按 `119.45.168.211:52154` 的 URI 和管线启动编号核对编码、参数集、关键帧及[解码与显示首帧](#video-recovery)。

**新载荷的网络接入。** `GstVideoReceiver::_makeSource()` 按 URI 选择接收方式。飞行视图的两路地址框用于 RTSP。接收器还支持直接传入 RTP 或 MPEG-TS 数据源。

| 接收器入口 | 载荷发送的数据 | 进入压缩视频解析器的过程 |
|---|---|---|
| `rtsp://` | RTSP 会话中的 RTP 视频 | `rtspsrc` 按 SDP 识别视频，协商 UDP 单播、UDP 组播或 TCP 交织传输。`parsebin` 选择解包器和解析器 |
| `udp://` | UDP 承载 RTP H.264，90 kHz 时钟 | `udpsrc` 按 H.264 RTP CAPS 交给 `parsebin` 解包 |
| `udp265://` | UDP 承载 RTP H.265，90 kHz 时钟 | `udpsrc` 按 H.265 RTP CAPS 交给 `parsebin` 解包 |
| `mpegts://` | UDP 承载 MPEG-TS | `udpsrc` → `tsdemux` 分离视频轨 → `parsebin` |
| `tcp://` | TCP 承载 MPEG-TS | `tcpclientsrc` → `tsdemux` 分离视频轨 → `parsebin` |

**新载荷的压缩格式。** `_filterParserCaps()` 决定接收器优先向上游解析器请求的格式。下表中“适配器输入”列给出各自声明的接收范围。`avc`、`avc3` 和 `hvc1` 使用长度前缀，`byte-stream` 使用 Annex B 起始码。上游的 `hev1` 或按单个 NAL 单元分段的数据需先由解析器整理成适配器接收的格式。

| 编码标准 | 接收器首选输出 | 适配器输入 | 启动解码所需数据 |
|---|---|---|---|
| **H.264（AVC）** | `video/x-h264`，`stream-format=avc` | `avc`、`avc3` 或 `byte-stream`，均要求 `alignment=au` | 有效的 SPS、PPS 和 IDR 关键图像。`h264parse` 在 IDR 处重发已取得的 SPS、PPS |
| **H.265（HEVC）** | `video/x-h265`，`stream-format=hvc1` | `hvc1` 的对齐方式由上下游协商，实测为 `au`。`byte-stream` 要求 `alignment=au` | `hvc1` 路径使用解码参数集和随机接入图像。原生 `byte-stream` 路径等待同一 AU 内依次出现 SPS、PPS 和 IRAP（NAL 类型 16～21），保留码流提供的 VPS |

**适配器输出。** 适配器内的 `h264parse` 或 `h265parse` 以 `config-interval=-1` 在 IDR 处补发已取得的参数集，再将压缩数据整理成 `byte-stream`、`alignment=au`、`parsed=true`。解码后队列最多保留两帧，队列满时丢弃旧帧。

**解码器选择。** `AndroidVideoDecoderPolicy::apply()` 为已注册的 QGC 适配器设置优先级 356，为可直接接入且 CAPS 匹配的厂商解码器设置 259。候选来自 `androidmedia` 的 `amcviddec-` 工厂，筛选时排除安全解码专用组件、软件解码器及 Android、Google 参考实现。HEVC 优先选低延迟组件。两种编码在各自的候选组内先按优先级从高到低排列，优先级相同时按工厂名升序排列。

**确认新载荷能在遥控器上硬解。** 先用 SDP 和压缩 CAPS 确认编码及格式，再将 Profile、Level、位深、色度采样、分辨率和帧率与目标遥控器的厂商解码能力逐项核对。双路使用时让两路同时播放，分别按 URI 和管线代次核对厂商 MediaCodec 组件名、`Decoder produced its first output frame` 和 `First decoded video frame reached the sink`。三项依次确认硬件选择、解码输出和显示端收帧。

<a id="video-recovery"></a>

#### 3.2.4 首帧判断、断流恢复与显示资源重建

**首帧记录。** 每次启动管线时，接收器发出 `videoPipelineGenerationStarted`。Android 第一路的 `AndroidVideoDecoderRecovery` 在 `RTSP_PIPELINE_START` 中记录 URI 和本次启动编号（`generation`）。同一地址重连后，程序按新编号分别记录压缩首帧、解码首帧和视频 sink 首帧。`onVideoPipelineError` 根据出错分支和本次已到达的阶段选择恢复方式。

**启动失败与超时。** `RTSP_PIPELINE_START_FAILED` 记录接收器启动返回的状态码。`RTSP_PIPELINE_TIMEOUT` 记录超时时的解码器工厂，以及本次拉流是否收到过压缩帧（`sourceFrameReceived`）、解码输出（`decoderFrameReceived`）和 sink 首帧（`sinkFrameReceived`）。三个标记均为真时，首帧已通过整条管线，按超时前的 RTP 和解码日志检查后续断流。

**4G 黑屏定位。** `fpv-start` 打开 `gcs.custom.video.fpvstream` 调试分类。启动标记为 `FPV_DIAGNOSTICS schema=2`。采集器在 A8 Mini 两条预设地址的管线进入播放状态前安装探针。连续有数据时约每 2 秒记录一次累计值，首包、首个压缩帧和首次识别到的关键帧立即记录。切换地址释放探针时，`FPV_RTP_IN` 和 `FPV_AU` 以 `final=true` 记录本轮收包和压缩帧总数。普通启动时关闭探针。

| 日志标记 | 观察位置及字段含义 |
|---|---|
| `FPV_SOURCE`、`FPV_SDP` | 从 `rtspsrc` 读回 `latencyMs`，随后在 `on-sdp` 信号到达时记录服务器返回会话描述的时间 |
| `FPV_RTP_CAPS`、`FPV_RTP_IN` | 在 `rtpbin` 的 `recv_rtp_sink_N` 上按会话记录输入。用 `media=video` 找到视频轨，核对 `encoding` 和 RTP 收包数 `received`。入口处检测到的 RTCP 控制包和异常包头分别计入 `rtcp`、`invalidHeaders` |
| `FPV_JITTER` | 按 RTP 会话和同步源标识符（SSRC）查询抖动缓冲。[GStreamer 统计字段](https://gstreamer.freedesktop.org/documentation/rtpmanager/rtpjitterbuffer.html#rtpjitterbuffer:stats)包括已输出包数 `pushed`、判丢包数 `lost`、迟到包数 `late`、重复包数 `duplicates` 和平均抖动 `avgJitterNs`（纳秒）。同一包可能先判丢再迟到，分别比较各计数器的增量 |
| `FPV_CONFIG` | 在压缩视频分流点读取编码、格式、分辨率、帧率、Profile、Level、位深和色度采样。解析 `codec_data` 中的配置参数集，记录 `configVPS/configSPS/configPPS`。以 `scanReady` 判断当前格式是否可按完整访问单元扫描 |
| `FPV_AU` | 在解码前扫描长度前缀或 Annex B 数据。`seen` 记录缓冲区总数，`inspected` 记录成功解析的访问单元数，`malformed` 记录格式异常数。H.264 的 IDR 和 H.265 的 IRAP 按图像计入 `keyframes`。帧内 `vps/sps/pps` 与配置参数集分开统计，解码成功以解码器实际输出首帧为准 |

| 信号 | 本次播放已完成的阶段 | 后续判断 |
|---|---|---|
| `sourceFrameReceived` | 接收器取得第一份压缩媒体数据 | 开始观察从压缩输入到显示首帧的耗时 |
| `videoDecoderSelected` | 确定编码、插件和解码器工厂 | 记录使用的解码路径和硬件候选 |
| `decoderFrameReceived` | 解码器输出首帧原始图像 | 已有解码图像时，继续检查显示分支与窗口资源 |
| `sinkFrameReceived` | 显示端收到首帧图像 | 结束首帧等待，第二路清零连续失败次数 |

**超时与重试。** 主路的 `AndroidVideoDecoderRecovery` 观察 Android GStreamer 的 RTSP 解码请求。第二路的 `DualVideoManager` 由接收状态、解码状态及首帧信号推进。

| 触发条件 | 等待时间和处理方式 |
|---|---|
| GStreamer 已有压缩帧，显示端仍在等待首帧 | 时限为 `max(rtspTimeout, 8 s) + 3 s`。当 `rtspTimeout=20 s` 时，从收到压缩帧起等待 23 s |
| 非 GStreamer 第二路已开始接收，解码尚未启动 | 等待 `clamp(rtspTimeout × 1000, 10000, 30000)` ms |
| 第二路连续失败 | 按失败计数 0、1、2、3、4 及以上，依次等待 1、2、4、8、15 s。GStreamer 收到显示首帧或其他后端进入解码状态时重置计数 |
| RTSP 服务端在首次 OPTIONS 请求阶段关闭连接 | 相同 URI 第一次重试启用 `short-header`。再次出现该错误时跳过 OPTIONS，从 DESCRIBE 开始协商，并关闭 RTSP keepalive |
| RTSP 已识别 H.265，源超时时仅有 CAPS | 同一 URI 和代次内尚无压缩帧、解码帧和显示帧时，`prepareCapsOnlyTimeoutRetry()` 可将 `hvc1` 改为原生 `byte-stream` 再启动一次 |
| H.265 收到压缩帧后未能解码，或解码分支明确报错 | `prepareHardwareRetry()` 优先从 `hvc1` 转为原生 `byte-stream`、`alignment=au`，后续按候选顺序尝试适配器和直接接入的厂商解码器。相同 URI 沿用已选路径，换源后重新选择 |

**A8 Mini 播放后停帧。** `A8RtspRecoveryPolicy::matches()` 选择主机地址等于 `sdkHost` 且区别于 `mt11SdkHost` 的 RTSP 或 RTSPS 会话。按默认地址，局域网 A8 Mini 的 `192.168.144.25` 匹配该条件，4G 的 `119.45.168.211` 走通用会话恢复流程。`A8RtspStreamRecovery` 每 250 ms 检查一次已显示画面、已收到 RTP 和解析后媒体数据、处于前台且当前未录像的会话。

| 观察项 | 恢复规则 |
|---|---|
| 解析后媒体停止 | 连续 6 s 未收到新的媒体数据时请求重建会话 |
| RTCP 时钟跳变 | 比较间隔在 30 s 以内的有效 Sender Report。NTP 时间增量或按 90 kHz 换算的 RTP 时间增量与本地经过时间相差超过 30 s 时，记录跳变 |
| 跳变后停帧 | 最近 10 s 内出现时钟跳变，RTP 和解析后的媒体数据均已停止至少 2 s 时请求重建 |
| 恢复频次 | 每代管线最多重建一次，同一 URI 在 60 s 内最多重建两次 |

**第二路图形资源。** 窗口发出 `sceneGraphInvalidated` 后，GUI 线程停用并释放接收器和显示端，通过 `renderItemEnabled` 卸载旧 GL 显示项。收到 `sceneGraphInitialized` 后重新创建显示项和接收器，恢复用户的暂停状态。窗口和初始化代次用于匹配回调。

<a id="pip-camera"></a>

#### 3.2.5 PIP 主辅画面交换与右侧相机栏联动

**主画面恢复。** `FlyView` 把地图、Video 1、Video 2 依次交给 `DualPipView` 的 `item1`、`item2`、`item3`。`_initializeLayout()` 读取 `MainFlyWindowView` 中的 `map`、`video1` 或 `video2`。缺少有效记录时，`MainFlyWindowIsMap` 为真则显示地图，否则按 Video 1、Video 2、地图的顺序选择可用项。`_reconcileLayout()` 在可用视频变化时重新分配主窗和两个辅窗。

**主画面与相机选择。** 点击辅窗时，`_activateSlot()` 将该项切到主窗，原主画面进入被点击的辅槽。`_applyLayout()` 更新各项的 `pipState`。主画面标识从 `DualPipView.mainViewKey` 经 `FlyView._cameraMainViewKey` 传入 `FlyViewTopRightColumnLayout._mainViewKey`。

**右侧入口与可用高度。** [FlyViewTopRightColumnLayout.qml](custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml) 把相机和设置按钮放在同一竖栏中，两个面板互斥。相机栏向左展开，上方是相机选择器，下方为等宽的两列操作区。两台相机都启用时，[CameraPayloadSelector.qml](custom/src/FlightDisplay/CameraPayloadSelector.qml) 集中显示连接状态。单相机模式将状态灯放回操作区顶部。滚动容器 `cameraColumnScroll` 在可用高度内裁剪内容，内容高度超过视口高度 1 px 以上时显示滚动提示，支持触摸滑动和滚轮操作。

**背景与操作反馈。** 右侧入口、相机选择器、两列操作区和设置面板采用 70% 不透明度的浅色背景（`#B3F8FAFB`）。[CameraControlHighlight.qml](custom/src/FlightDisplay/CameraControlHighlight.qml) 用浅灰底色（`#DFE3E6`）、深色图标和至少 2 px 的圆角描边（`#AEB7BE`）标识当前入口、相机、设置页和通信链路。TOF／手动拍照按照设备确认的模式高亮。按下时底色短暂加深至 `#CBD2D7`，离线相机的描边淡化为 `#CBD3D9`。连接、SD 卡和录像状态独立显示。

`FlyView.qml` 中的 `cameraSettingsBounds` 取右下角罗盘和底部中央仪表占用高度的较大值作为下边距。两个设置弹层都按这个区域计算上缘和可用高度。关闭、切页或重新展开时，主画面与相机选择按下表同步。

| 用户操作或事件 | 界面行为 |
|---|---|
| 右侧相机图标 | `_cameraControlsExpanded` 初值为 `false`。点击后向左展开，关闭链路弹层并执行 `syncCameraToMainView()`。再次点击收起，调用 `closeTransientUi()` 关闭临时菜单和参数弹层 |
| Video 1 成为主画面 | A8 Mini 模块已启用时选择索引 0，`cameraControlLoader` 加载 `GimbalCameraControl.qml` |
| Video 2 成为主画面 | Rouke 模块已启用时选择索引 1，`cameraControlLoader` 加载 `RoukeCameraControl.qml` |
| 地图成为主画面或模块启用状态变化 | `normalizeSelectedCamera()` 保留当前可用相机。当前模块已关闭时选择另一已启用模块。两个模块均关闭时收起相机栏 |
| 收起时切换主视频 | 继续监听主画面标识。再次展开时复核当前主视频，直接显示对应控制栏 |
| 手动选择相机 | 两个模块均启用时显示 `CameraPayloadSelector`。`selectCamera()` 先关闭原相机的临时界面，再加载选中的控制栏 |
| 相机图标下方的设置入口 | `toggleLinkSettings()` 收起相机栏，调用 `showPage(0)` 打开通信页，可从左侧切换至视频页。再次点击关闭弹层 |
| 控件提示 | [CameraControlToolTip.qml](custom/src/FlightDisplay/CameraControlToolTip.qml) 默认延迟 450 ms 显示，2 s 后自动关闭。`thermalControlsVisible=true` 时，[视频模式菜单](custom/src/FlightDisplay/GimbalCameraControl.qml)的选项将显示延迟设为 350 ms |

**辅窗尺寸。** 两个辅窗共用 `_pipSize`。初始宽度为父容器的 20%，高度为宽度的 9/16。拖动时用按下时宽度加上父坐标系内的水平位移，将宽度限制在父容器的 10%～75%。`IsPIPVisible` 保存两个辅窗的展开状态。桌面端 `_showWindow()` 将内容移到独立窗口，窗口关闭后放回辅槽。

<a id="video-source-files"></a>

#### 3.2.6 代码入口

| 功能 | 源码定位 | 关键实现 |
|---|---|---|
| 两路视频与相机绑定 | [CustomPlugin.cc](custom/src/CustomPlugin.cc) | `createVideoSink()`、媒体绑定与解码策略安装 |
| 主路接收与地址初始化 | [VideoManager.cc](src/VideoManager/VideoManager.cc)、[GimbalVideoStreamSupport.cc](custom/src/Gimbal/GimbalVideoStreamSupport.cc)、[VideoCustomSettings.cc](custom/src/Settings/VideoCustomSettings.cc) | 主路接收器启停、A8 Mini 初始配置、第二路地址迁移 |
| 第二路生命周期 | [DualVideoManager.cc](custom/src/VideoManager/DualVideoManager.cc) | 配置检查、窗口初始化、代次、重连和图形资源恢复 |
| 源、parser 与录像分支 | [GstVideoReceiver.cc](src/VideoManager/VideoReceiver/GStreamer/GstVideoReceiver.cc) | URI 协议识别、RTSP 参数、压缩码流和显示分支 |
| A8 Mini 码流诊断 | [FpvStreamDiagnostics.cc](custom/src/VideoManager/VideoReceiver/GStreamer/FpvStreamDiagnostics.cc)、[FpvAccessUnitStats.h](custom/src/VideoManager/VideoReceiver/GStreamer/FpvAccessUnitStats.h) | 监听 RTSP 会话、RTP 入口和抖动缓冲，在解码与录像分支前检查压缩帧 |
| Android 解码选择 | [AndroidVideoDecoderPolicy.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidVideoDecoderPolicy.cc) | factory 筛选、rank 和适配器注册 |
| 封装转换 | [AndroidH264HardwareDecoderAdapter.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidH264HardwareDecoderAdapter.cc)、[AndroidH265HardwareDecoderAdapter.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidH265HardwareDecoderAdapter.cc) | parser、CAPS filter、MediaCodec 和 2 帧队列 |
| H.265 路径与格式 | [AndroidH265DecoderRoutePolicy.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderRoutePolicy.cc)、[AndroidH265DecoderCapsPolicy.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderCapsPolicy.cc) | 选择硬解路径，检查解码器的输入格式 |
| H.265 恢复 | [AndroidH265DecoderFallback.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidH265DecoderFallback.cc)、[AndroidVideoDecoderRecovery.cc](custom/src/VideoManager/VideoReceiver/GStreamer/AndroidVideoDecoderRecovery.cc) | 逐 URI 路由、首帧和错误处理 |
| A8 播放停滞 | [A8RtspRecoveryPolicy.cc](custom/src/VideoManager/VideoReceiver/GStreamer/A8RtspRecoveryPolicy.cc)、[A8RtspStreamRecovery.cc](custom/src/VideoManager/VideoReceiver/GStreamer/A8RtspStreamRecovery.cc) | RTP/RTCP 观察、停滞时限与恢复预算 |
| PIP 与相机栏 | [FlyView.qml](custom/src/FlightDisplay/FlyView.qml)、[CameraControlToolTip.qml](custom/src/FlightDisplay/CameraControlToolTip.qml)、[DualPipView.qml](custom/src/FlightDisplay/DualPipView.qml)、[FlyViewTopRightColumnLayout.qml](custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml) | 主画面身份、交换、缩放及相机同步 |
| 两路地址 | [VideoCustom.SettingsGroup.json](custom/src/Settings/VideoCustom.SettingsGroup.json)、[VideoSettings.qml](custom/src/UI/AppSettings/VideoSettings.qml)、[FlyViewLinkSettings.qml](custom/src/FlightDisplay/FlyViewLinkSettings.qml) | 共享 Fact、编辑提交和持久化 |

---

<a id="a8"></a>

### 3.3 SIYI A8 Mini 相机控制

<a id="a8-controls"></a>

#### 3.3.1 相机栏与 Video 1

A8 固定使用 Video 1。右侧相机栏通过 SIYI UDP 控制变倍、拍照和录像，设备 SD 状态来自相机回复。[本地照片和录像](#media)取自 Video 1，不随 PIP 位置改变。顶部云台栏和 CH10 的姿态命令发给[当前飞行器的活动 MAVLink 云台](#gimbal)。CH10 同时通过 SIYI SDK 将 A8 Mini 镜头设为 1.0×。

| 功能层 | 实现对象 | 输入、处理和输出 |
|---|---|---|
| 控件交互 | `GimbalCameraControl.qml`、`GimbalZoomControl.qml` | 处理按下和释放，显示目标倍率和录制状态，长按时保存操作对象 |
| 状态管理 | `GimbalControlManager` | 汇总 SDK 在线状态、卡录能力、视频尺寸、倍率目标、相机操作和本地媒体状态，向 QML 发布属性及变化信号 |
| 倍率规划 | `A8MiniZoomPolicy`、`ZoomStepPolicy` | 由步长、当前目标、卡录分辨率上限计算合法档位和长按显示目标，将目标与主动查询的实测倍率比较 |
| 协议收发 | `SiyiSdk`、`SiyiProtocol` | UDP 写出、数据报拆帧、长度/CRC/ACK 校验和有效应答分发 |
| 视频绑定 | `CustomPlugin` | 创建设置与 Manager，将 Video 1 接收器、视频项、协商尺寸和录像结果绑定到 A8 |

<a href="docs/assets/custom-development/diagrams/05-a8-camera-control.svg"><img src="docs/assets/custom-development/diagrams/05-a8-camera-control.svg" alt="A8 相机控制与设备状态回读" width="50%" /></a>

A8 Mini 操作区上排为放大和缩小，下一行显示倍率，下排为拍照和录像。底部居中显示 SD 状态。收起时取消正在进行的触控长按，已启动的录像、设备收包和遥控输入继续运行。面板选择与布局见 [3.2.5](#pip-camera)。

<a id="a8-connection"></a>

#### 3.3.2 连接设置、在线检测与倍率上限

“应用设置 → 飞行视图”中的云台相机设置使用 `GimbalControl` 组。A8 的开关、地址、端口和 CH9 方向位于 SIYI A8 Mini 分组。两路共用的本地保存开关位于“应用设置 → 视频”。

| Fact 键 | 类型与默认值 | 可设置范围 | 运行作用 |
|---|---|---|---|
| `enabled` | bool，true | true / false | 启停 SDK 查询并控制相机栏可用状态 |
| `sdkHost` | string，`192.168.144.25` | 可解析的 IP 地址 | SIYI UDP 控制目标地址 |
| `sdkPort` | uint32，37260 | 1～65535 | SIYI UDP 控制目标端口 |
| `zoomStep` | double，1.0x | 0.1～4.5x，内部按 0.1x 量化 | 短按档距与长按目标档位的共同步长 |
| `uniRcZoomDirectionReversed` | bool，false | true / false | 反转 CH9 放大/缩小方向，触控按钮保持原方向 |
| `localMediaStorageEnabled` | bool，true | true / false | A8、Rouke 共用的本地媒体支路开关 |

**在线检测。** A8 Mini 的 `0x00` 心跳用于 TCP。QGC 通过 UDP 连接相机，用 `0x0A` 相机状态应答判断 SDK 是否在线。应答通过协议校验，且 `recordingStatus` 为 0～3 时，`GimbalControlManager` 更新最近一次有效应答时间。无卡和视频数据丢失也是有效的设备状态。

| 阶段 | 触发条件 | QGC 处理 |
|---|---|---|
| 发现相机 | 启动时 A8 已启用，或运行中启用 A8、更改 SDK 地址或端口 | 普通 UDP 套接字立即发送 `0x0A`，等待期间每 2 s 再查询一次。控制栏保持灰色 |
| 首次连接 | 普通 UDP 套接字收到第一条有效 `0x0A` 应答 | 设置 `sdkResponding=true`，点亮 A8 在线指示并更新录像和 SD 状态。立即读取卡录参数 `0x20` 与最大倍率 `0x16` |
| 维持在线 | 已连接，持续收到状态应答 | 复用[云台模式查询](#gimbal-feedback)的 `0x0A` 应答。距上次有效应答满 5 s 时，普通 UDP 套接字补发一次 `0x0A`。再等 1.5 s 仍无应答时重试一次 |
| 失联与重连 | 距上次有效应答满 8 s | 设置 `sdkResponding=false`，控制栏变灰，清除当前连接的卡录参数、倍率及设备状态。立即恢复每 2 s 探测，收到有效应答后重新初始化 |

**参数补查。** `0x20` 和 `0x16` 分别计时。每项首次发送后，若仍缺有效值，每 2 s 补查一次，累计发送 3 次后改为每 30 s 补查。收到有效值即停止该项查询，缓存保留至本次连接结束。例如已收到卡录分辨率而缺少最大倍率时，程序按卡录模式上限计算档位，只补查 `0x16`。

**触控与 CH9 变倍。** `zoomControlsUnlocked` 要求 `enabled && videoStreamAvailable && maximumZoomKnown`。程序按当前倍率和步长计算下一档，触控还检查 `sdkResponding` 和该方向是否有可用档位。

**CH10 固定倍率。** A8 Mini 各卡录模式的最低倍率均为 1.0×。启用 A8 Mini 控制后，[CH10 回中与俯视](#a8-rc-channels)直接指定该倍率，无需等待 Video 1 解码、卡录模式或起始倍率回读。

| 数据 | 接收条件 | 用途 |
|---|---|---|
| Video 1 拉流尺寸 | 当前解码会话为 1920×1080 或 1280×720。优先取协商尺寸，备用的 VideoManager 尺寸须稳定 1000 ms | 确认视频可用，停止解码后重新检查 |
| 卡录参数 `0x20` | `streamType=0`，宽高须命中下表 | 确定卡录模式上限。分辨率未知时等待有效参数，暂停触控和 CH9 变倍 |
| 设备最大倍率 `0x16` | 1.0～6.0x | 如有有效值，取它与模式上限中的较小值 |

| 卡录分辨率（宽×高） | 模式上限 | 步长为 1.0x 且设备未进一步限幅时的目标 |
|---|---|---|
| 3840×2160、4096×2160 | 1.0x | 1.0 |
| 2560×1440 | 3.5x | 1.0、2.0、3.0、3.5 |
| 1920×1080 | 5.5x | 1.0、2.0、3.0、4.0、5.0、5.5 |
| 1280×720 | 6.0x | 1.0、2.0、3.0、4.0、5.0、6.0 |

<a id="a8-protocol"></a>

#### 3.3.3 SIYI 帧格式与命令

```text
55 66 | CTRL=01 | LEN:uint16LE | SEQ=0000 | CMD:uint8 | DATA[LEN] | CRC16LE
```

发送帧长为 `10+LEN` 字节。CRC 初值为 0，多项式为 `0x1021`，覆盖帧头至 DATA。普通接收套接字校验来源 IP，完整拆出数据报中的各帧，检查长度、CRC 和应答标志 `CTRL=02`。模式专用查询还校验来源端口，见 [3.6](#gimbal)。

| 功能 | CMD | 请求 DATA | 回复处理与业务结果 |
|---|---|---|---|
| 连续变倍 | `0x05` | int8，−1 缩小、0 停止、+1 放大 | 应答倍率按小端 uint16 除以 10 解码，停止后由 `0x18` 回读实际倍率 |
| 绝对倍率 | `0x0F` | 整数位、十分位各 1 字节。CH10 的 1.0× 为 `01 00`，5.5× 为 `05 05` | `0x0F` 应答表示受理结果，`0x18` 回读实际倍率 |
| 最大倍率 | `0x16` | 空 | 解析设备倍率上限，用于能力交叉确认 |
| 当前倍率 | `0x18` | 空 | 优先按整数/十分位编码解析，兼容小端 uint16/10 的有效返回值，如 `0A 00` → 1.0x |
| 卡录参数 | `0x20` | `00`，streamType=0 | 获取编码类型、宽高、码率 kbps、帧率，宽高进入倍率和本地照片尺寸策略 |
| 相机状态 | `0x0A` | 空 | 更新在线、录像和 SD 状态。模式查询专用端口同时读取云台运动模式 |
| 设备拍照 | `0x0C` | `00` | `0x0B` infoType=0 确认拍照成功，1 表示失败 |
| 设备录像切换 | `0x0C` | `02` | 通过随后 `0x0A` 的 `recordingStatus` 确认启停，`0x0B` infoType=4 表示录像失败 |
| 显式运动模式 | `0x0C` | `03`=Lock，`04`=Follow | 使用专用 `0x0A` 模式查询形成回读闭环，见 [3.6](#gimbal) |

<a id="a8-zoom"></a>

#### 3.3.4 短按步进、长按连续变倍与倍率回读

**倍率初始化。** 确定倍率上限后，程序通过 `0x18` 读取镜头的实际倍率，作为下一次变倍的起点。参考值确认后停止空闲查询。变倍操作结束、倍率上限变化或视频恢复后缺少参考值时，程序重新回读。

**短按。** 在按钮内释放且按压不足 420 ms 时，`zoomIn()/zoomOut()` 调用 `_sendZoomStep()`。合法档位从 1.0x 按 `zoomStep` 递增，最后一档包含精确上限。以 1080P 卡录、上限 5.5x、步长 1.0x 为例，5.0x 放大一档到 5.5x，反向一步回到 5.0x。前一目标还在等待确认时，连续点击从该目标继续计算。

**绝对倍率确认。** 写出 `0x0F` 后立即显示目标，350 ms 后发送 `0x18`，单次查询等待 1000 ms，本次操作限时 10 s。`TargetTracker` 将主动查询的实测值量化到 0.1x，一次与目标相差不超过 0.051x 的样本即可确认。中间值只更新实测记录，随后继续查询。

**长按。** 按下时保存本次操作的 Manager。达到 420 ms 后调用 `startZoomWithPressDuration()`，端点仍在线但启动条件暂未满足时，每 100 ms 重试，直至启动或手势结束。

| 阶段 | 命令与界面变化 |
|---|---|
| 起步 | 首个目标已到上限或下限时，只发一次绝对倍率命令。否则向当前端点发一次非零 `0x05`，保存地址和端口 |
| 保持 | 每 120 ms 按总按压时长 `t`（ms）更新显示。沿合法档位前进 `max(1, floor(t/600 + 0.5))` 档，最多到端点。此定时器只推进目标，连续运动期间暂停常规倍率查询 |
| 停止 | 释放、显示到达端点或 60 s 看门狗超时时，向启动时的地址发送 `0x05=0`。80 ms 后补发，补发失败可再试一次。新动作开始前先处理未发完的停止请求 |
| 停后回读 | 功能仍启用且上限已知时，350 ms 后用 `0x18` 读取实际值。显示保留长按目标，不因实测值有偏差而自动补发绝对倍率命令 |
| 取消 | 控件隐藏、应用失去活动状态或切换 Manager 时，`cancelZoomGesture()` 取消原对象的触控动作。解码停止或倍率能力失效也会终止连续运动 |

<a id="a8-capture"></a>

#### 3.3.5 拍照、录像与 SD 指示

**拍照。** 按钮要求 `enabled && sdkResponding`。`takePhoto()` 在本地保存开启时尝试抓图，设备端同一时间只等待一条拍照命令，限时 2 s。收到匹配的成功反馈后增加设备照片计数。本地写入成功另计，两种计数变化都能触发拍照提示。

**录像。** `0x0C=02` 每次切换设备录像状态。Manager 记录期望的开始或停止状态，发出切换命令 400 ms 后通过普通 UDP 套接字查询 `0x0A`，在 2500 ms 内核对 `recordingStatus`。录像命令由该套接字的应答确认。

**SD 指示。** 程序按下表从 `0x0A` 应答读取 SD 状态，设备失联时清除。等待录像命令确认期间，SD 指示只取普通 UDP 套接字的回包。只有 `sdCardStatusKnown && sdCardInserted` 成立才显示绿点。

| `recordingStatus` | 录像解释 | SD 指示状态 |
|---|---|---|
| 0 | 已确认停止 | 插卡状态未确认，红点 |
| 1 | 已确认录制 | 已确认有卡，绿点 |
| 2 | 无存储卡，录像停止 | 已确认无卡，红点 |
| 3 | 视频数据丢失，录像状态不可用 | 插卡状态未确认，红点 |

| 属性 | 按钮与计时规则 |
|---|---|
| `recordingSessionActive` | 存在录像请求、正在录制或尚待收尾时，下一次操作为停止 |
| `videoRecordingAvailable` | 设备命令或本地启停仍在等待时禁用。有会话时可停止。新建会话要求本地保存已开启且 Video 1 正在接收视频，或 A8 已启用且相机状态已知。通过界面开始录像还要求 SDK 在线 |
| `cameraRecordingPending`、`localRecordingPending` | 分别表示设备录像状态待确认、本地接收器启停待完成 |
| `recordingSessionCapturing` | 本地已录制，或设备已录制且命令不在等待中。此时开始计时，等待且尚未采集时显示琥珀色提示 |

<a id="a8-rc-channels"></a>

#### 3.3.6 CH7、CH8 手动姿态检测，CH9 变倍与 CH10 回中／俯视联动 1.0×

`UniRcChannelController::_handleChannelPacket()` 从 [UniRC SDK](#unirc) 的 `0x42` 帧读取 CH7～CH10。请求推送频率为 20 Hz，每帧有 16 个有符号 16 位整数。下表均为 SDK 原始值，区间包含两端。

| 通道／下标 | 功能与有效范围 | 低值区 | 中位或过渡区 | 高值区 | 默认行为 |
|---|---|---|---|---|---|
| CH7／6 | yaw 偏转检测，900～2100 | 900～1399 手动偏转 | 1400～1600 中位，中心 1500 | 1601～2100 手动偏转 | 两侧均将 CH10 下一动作设为回中 |
| CH8／7 | pitch 俯仰检测，900～2100 | 900～1399 手动俯仰 | 1400～1600 中位，中心 1500 | 1601～2100 手动俯仰 | 两侧均将 CH10 下一动作设为回中 |
| CH9／8 | 镜头变倍，900～2100 | 900～1474 缩小（−1） | 1475～1525 中位（0） | 1526～2100 放大（+1） | 先回中位解锁，`uniRcZoomDirectionReversed=false`，设为 true 后交换两侧方向 |
| CH10／9 | 回中或俯视 90°，900～2100 | 900～1250 松开 | 1251～1749 保持按键状态 | 1750～2100 按下 | 先松开，再按下时触发一次。首次回中，每次新动作同时将倍率设为 1.0× |

**同一帧的处理顺序。** CH9、CH10 均有效时，先检查 CH7、CH8。任一有效轴偏离中位时，每帧调用一次 `noteManualAttitudeInput()`，将下一动作设为回中。随后处理 CH10 按下沿。若协调器启动新动作，本帧优先执行 1.0× 变倍。其余帧按 CH9 的方向处理。

**CH9 变倍。** `_applyZoomDirection()` 按方向变化调度变倍。默认配置且有足够倍率余量时，`1500 → 1700 → 1500` 表示解锁、放大、停止。反向后相同输入改为缩小。修改方向会停止当前遥控变倍，CH9 重新等待中位，CH10 重新等待松开。

| 输入变化 | CH9 处理 |
|---|---|
| 离开中位 | `startUniRcZoom()` 先结束触控连续运动，以 420 ms 为初始时长直接进入长按算法。只有方向可用、视频和倍率能力就绪且已有倍率参考值才能启动 |
| 同向保持 | 连续运动时刷新 60 s 看门狗。已接受且到达端点的动作不重复发出。尚未启动成功时，至少间隔 250 ms 重试 |
| 回到中位或直接换向 | 清除已接受的方向。仍在连续运动时先调用 `stopUniRcZoom()`，换向时再启动新方向。遥控连续运动期间触控不能接管 |
| 350 ms 未收到有效帧，或 CH9、CH10 任一越界 | 取消当前遥控变倍，CH9 重新等待中位，CH10 重新等待松开。Rouke 继续按 CH11～CH14 的值独立判定 |

**CH10 姿态与 1.0× 变倍联动。** `1200 → 1800 → 1800` 只触发一次 `requestNextCh10Action()`。协调器接受新请求后，QGC 在同一帧启动两条控制流程。

| CH10 动作 | MAVLink 姿态控制 | SIYI SDK 镜头控制 |
|---|---|---|
| 回中 | `_sendFinalCenter()` 调用 `centerGimbal()`，最终执行 `sendPitchBodyYaw(0, 0)`。俯仰 0°，相对机体偏航 0° | `resetZoomForCh10()` 发送一次绝对变倍 `0x0F`，数据 `01 00`，目标 1.0× |
| 垂直俯视 90° | `_sendPitch90()` 调用 `sendPitchBodyYaw(-90, 0)`。俯仰 −90°，相对机体偏航 0° | `resetZoomForCh10()` 发送一次绝对变倍 `0x0F`，数据 `01 00`，目标 1.0× |

**发送时序。** 姿态控制先申请云台主控制权，确认持权后再通过 `COMMAND_LONG`（ID 76）发送 `MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000）。变倍在申请控制权时即发往 A8 Mini，默认端点为 `192.168.144.25:37260`。约 350 ms 后用 `0x18` 查询实际倍率。SDK 在线时，视频中断或卡录模式未知仍可回读 CH10 的固定倍率。姿态应答独立决定下一次按键的动作。

**变倍优先级。** 正在连续变倍时，先向启动变倍的端点发送 `0x05`、数据 `00` 停止运动，完成停止补发后再设为 1.0×。若已有绝对倍率目标等待确认，新目标替换旧目标。CH9 仍偏离中位时，拨轮须先回到 1475～1525，再次拨动才恢复变倍。

**CH10 动作交替。** 再次触发须先松开按钮，并等当前姿态请求结束。`Ch10GimbalActionState` 保存下一动作及版本号 `revision`。协调器在请求开始时记录版本，最终姿态命令的 `COMMAND_ACK`（ID 77）返回成功且版本仍匹配时，按下表交替。

| 事件 | 下次 CH10 动作 |
|---|---|
| 初始化、切换活动飞行器或云台、检测到 CH7 或 CH8 手动输入 | `Recenter`，pitch=0°、body yaw=0° |
| CH10 回中或顶部 Center 的最终命令确认成功 | `Pitch90`，pitch=−90°、body yaw=0° |
| CH10 俯视的最终命令确认成功 | `Recenter`，pitch=0°、body yaw=0° |
| 顶部 Tilt 90 或 Yaw Lock／Follow 已发出 | 立即设为 `Recenter`，pitch=0°、body yaw=0° |
| 命令拒绝、超时或回执对应的版本已过期 | 保留当前下一动作，旧回执不能覆盖后来的手动输入 |

申请控制权、预激活和最终回执条件见 [3.6 云台姿态与控制权](#gimbal)。4G 模式还会通过 `RC_CHANNELS_OVERRIDE`（ID 70）独立转发原始通道，见 [3.11](#comms)。

<a href="docs/assets/custom-development/diagrams/06-a8-remote-channels.svg"><img src="docs/assets/custom-development/diagrams/06-a8-remote-channels.svg" alt="A8 遥控通道处理与云台姿态交替" width="50%" /></a>

<a id="a8-source-files"></a>

#### 3.3.7 源码定位

| 功能定位 | 源码入口 |
|---|---|
| Fact 键、默认值和可调范围 | [GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json)、[GimbalControlSettings.cc](custom/src/Gimbal/GimbalControlSettings.cc) |
| 触控手势与一级栏 | [GimbalZoomControl.qml](custom/src/FlightDisplay/GimbalZoomControl.qml)、[GimbalCameraControl.qml](custom/src/FlightDisplay/GimbalCameraControl.qml)、[FlyViewTopRightColumnLayout.qml](custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml) |
| 在线检测与参数补查 | [A8MiniSdkPollPolicy.h](custom/src/Gimbal/A8MiniSdkPollPolicy.h) 计算查询项、下次查询时间及失联期限。[GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc) 的 `_pollSdk()` 发出请求，`_handleCameraSystemStatus()` 处理状态应答 |
| 变倍操作与实际倍率回读 | [GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc) 中的 `_sendZoomStep()`、`_startZoomWithPressDuration()`、`_handleCurrentZoom()` |
| 倍率计算与合法档位 | [A8MiniZoomPolicy.cc](custom/src/Gimbal/A8MiniZoomPolicy.cc)、[ZoomStepPolicy.cc](custom/src/Gimbal/ZoomStepPolicy.cc) |
| SIYI 帧及 UDP 收发 | [SiyiProtocol.cc](custom/src/Gimbal/SiyiProtocol.cc)、[SiyiSdk.cc](custom/src/Gimbal/SiyiSdk.cc) |
| CH7～CH10 区间、判定顺序与输入超时 | [UniRcChannelPolicy.h](custom/src/Android/UniRcChannelPolicy.h)、[UniRcChannelPolicy.cc](custom/src/Android/UniRcChannelPolicy.cc)、[UniRcChannelController.cc](custom/src/Android/UniRcChannelController.cc) |
| CH10 下一动作与回执版本 | [Ch10GimbalActionState.h](custom/src/Gimbal/Ch10GimbalActionState.h)、[GimbalCenterCoordinator.cc](custom/src/Gimbal/GimbalCenterCoordinator.cc) |
| CH10 姿态与倍率联动 | [GimbalController.cc](src/Gimbal/GimbalController.cc) 的 `centerGimbal()`、`sendPitchBodyYaw()` 发送姿态命令。[GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc) 的 `resetZoomForCh10()` 设置 1.0×，`_handleCurrentZoom()` 核对实测倍率 |
| 视频对象与业务对象绑定 | [CustomPlugin.cc](custom/src/CustomPlugin.cc) 中的 `_ensureGimbalControlManager()`、`createVideoSink()` |

---

<a id="rouke"></a>

### 3.4 Rouke 载荷相机、MAVLink 消息 ID 53022 与设备校时

<a id="rouke-links"></a>

#### 3.4.1 Video 2 与载荷控制链路

Rouke 固定使用 Video 2。`DualVideoManager` 从 RTSP 地址拉流，`RoukePayloadController` 通过独立 UDP 套接字收发 `VK_PAYLOAD_DATA_RELAY`（ID 53022）。视频首帧可以触发参数补读，载荷是否在线由控制链路的回复判定。

| 对象 | 职责 |
|---|---|
| `RoukeCameraControl`、`RoukeCameraSettings` | 一级动作栏、四个设置页、参数草稿和设备确认值的显示 |
| `RoukeControlManager` | 绑定 QML、配置及 Video 2，触发参数初始化、SD 查询及本地拍照录像 |
| `RoukePayloadController` | 收发 UDP 数据报，关联命令与应答，保存参数、在线状态和校时进度 |
| `RoukeProtocol` | 编解码 JSON 内层帧、按 128 字节分片并重组接收流 |
| `RoukeGimbalController` | 将 CH11～CH14 转为速度和回中命令，处理解锁、停轴与超时 |

<a href="docs/assets/custom-development/diagrams/07-rouke-control-topology.svg"><img src="docs/assets/custom-development/diagrams/07-rouke-control-topology.svg" alt="Rouke 控制、独立校时与视频数据链" width="50%" /></a>

<a id="rouke-connection"></a>

#### 3.4.2 连接设置与在线判定

“应用设置 → 飞行视图 → Rouke”的连接和速度设置保存在 `GimbalControl` 组。Video 2 的地址由 `VideoCustomSettings` 写入 `Video` 组。

| Fact / 属性 | 类型 | 默认值 | 接受范围与用途 |
|---|---|---|---|
| `roukeEnabled` | bool | true | 模块启停 |
| `roukeUdpHost` | string | `192.168.144.110` | 机载电脑 IPv4 地址 |
| `roukeUdpPort` | uint32 | 8888 | 1～65535，常规载荷命令及载荷在线时的机载电脑校时 |
| `roukeLocalPort` | uint32 | 0 | 0～65535，0 由系统分配本地接收端口 |
| `roukePayloadAddress` | int32 | 0 | 0～65535 对应 `payload_addr`，-1 禁止控制发送 |
| `Video/secondaryRtspUrl` | string | `rtsp://192.168.144.100:8554/live` | 第二路 RTSP 地址，留空停用该路视频 |

`setConfiguration()` 在端点变化时重绑套接字并清空相机参数及待发队列。机载电脑应将回复发回 QGC 实际绑定的本地端口。三轴上限及方向设置见 [3.4.10](#rouke-rc-channels)。

| 状态 | 判定条件 | 影响 |
|---|---|---|
| `available()`／`controlAvailable` | 功能启用、IPv4 和目标端口有效、本地套接字已绑定、地址码为 0～65535 | 可发送 UDP 请求，包括参数读取、SD 查询和遥控速度 |
| `sdkResponding` | 最近 10 s 收到地址匹配的有效 `source=psdk,target=msdk` 内层帧 | 允许设备操作和参数应用。超时清除画面来源、录像、SD 和测距的已知状态，参数保留上次确认值 |
| `pending` | 相机动作或参数请求正在等待回执 | 串行执行相机命令。回中、SD 查询、机载电脑校时和载荷校时各自独立等待 |
| `gimbalCenterPending` | 正在等待回中应答 | 暂停非零速度输出，禁止重复回中 |

<a id="rouke-controls"></a>

#### 3.4.3 一级相机栏与四页设置

**两列布局。** 一级栏前三行依次为切换视角／对焦模式、回中／设置、拍照／录像。SD 卡指示下方，左侧“对焦”触发一次自动对焦，右侧“存储”保存当前焦距值。底部的“TOF”和“手动”共用一块浅色圆角背景，与上一行通过留白分组。载荷确认的当前拍照模式以浅灰色高亮。功能开启即可浏览设置，离线时仍能编辑参数草稿和本地速度上限。

**单击切换视角。** [RoukeCameraControl.qml](custom/src/FlightDisplay/RoukeCameraControl.qml) 在切换图标下方默认显示 `LR1`。点击图标后，[RoukeControlManager](custom/src/Gimbal/RoukeControlManager.h) 将 `switchView()` 交给 [RoukePayloadController](custom/src/Gimbal/RoukePayloadController.cc) 处理。首次点击调用 `setView(4)` 选择 LR1。确认后再点击调用 `setView(5)` 选择 OV2735，图标下方在成功应答后显示 `OV`。此后每次点击在两个视角之间切换。

**视角回执与重试。** 等待期间保留原标签并锁定切换按钮。超过 3.5 秒仍未收到回执时，`_viewRetryTarget` 保存本次目标，下次点击重发该目标。若回执携带 `view_type`，控制器先核对目标值。协议允许回执的 `data` 为空，此时同一目标的重试可由成功回执确认。更换通信端点后恢复初始状态。

**对焦模式切换。** 一级栏和“相机参数 → 对焦与镜头”默认显示手动对焦 `MF`（4）。打开界面时保留设备的上电设置，参数页在首次成功应答前显示“尚未确认”。点击一级栏的模式按钮调用 `toggleFocusMode()`，首次请求单次自动对焦 `AF_S`（0），界面显示为 `AF-S`。确认后再点击切回 `MF`。在参数页选用 `AF_A`、`AF_C` 或 `DMF` 后，点击一级栏模式按钮切到 `AF_S`。

**模式回执。** 两个入口通过 `setCameraParameter("focusMode", mode)` 提交设置，共用 `cameraParameters.focusMode` 中的确认值。等待应答时保留原标签。若切换超时，一级栏显示 `AF/MF`，再次点击重试上次的切换目标。

**一次对焦与存储焦距值。** 左侧按钮在 `AF_S`、`AF_A` 或 `AF_C` 模式确认后可用，点击触发一次自动对焦。右侧存储按钮让载荷将当前焦距值写入设备文件。QGC 收到成功回执后，存储图标右上角的绿点亮起 1.5 秒。各操作的命令与回执见 [3.4.8](#rouke-commands)。

| 设置页 | 分组与控件 | 数据源和交互 |
|---|---|---|
| 相机参数 | 曝光与色彩、对焦与镜头、图像输出 | 8 项相机参数，逐项草稿、读取、应用、确认徽标 |
| 测距拍照 | TOF 实时距离、拍照模式、触发开关、触发距离阈值 | 实时距离和触发阈值均显示为 m。阈值默认 80 m，发送时换算为整数厘米 |
| 设备校时 | 本机时间、机载电脑、载荷设备 | 两个目标独立状态与“校时”按钮 |
| 控制 | yaw/pitch/roll 最大速度、载荷设备程序控制 | 速度写本地 Fact，退出程序发 `program_exit` |

**面板尺寸与操作。** [RoukeCameraSettings.qml](custom/src/FlightDisplay/RoukeCameraSettings.qml) 优先在一级栏左侧打开。令 `W` 为默认字体像素宽，`H` 为默认字体像素高。面板最大宽度为 `48W`，最大高度为 `23H`。四页共用固定外框和底部连接状态，各页独立滚动，重新打开时回到相机参数页顶部。

**窄屏布局。** 窗口宽度不足 `42W`，或一级栏左侧空间不足 `37W` 时，竖向导航只显示图标。`minimumFormWidth` 根据导航、输入框和内外边距计算最小表单宽度。左侧空间充足时保留整个一级栏，空间不足时弹层在窗口内展开，参数名、输入框和应用按钮按可用宽度换行。

| 公共样式/尺寸 | 实现规则 |
|---|---|
| 面板与导航 | 面板底色 `#B3F8FAFB`，圆角 `0.6H`。选中页使用浅灰底色 `#DFE3E6`、灰色描边 `#AEB7BE` 和深色图标文字 `#14232E`，参数分组以标题和细分隔线区分 |
| 参数框宽度 | `TextMetrics`/`FontMetrics` 测量最长选项、整数、单位和箭头，形成共享 `settingsEditorWidth` |
| 控件高度 | `max(defaultFontPixelHeight×1.65, 移动端 minTouchPixels×0.75)` |
| 应用与校时按钮 | 四页共用 [RoukeCameraButton.qml](custom/src/FlightDisplay/RoukeCameraButton.qml)。按钮以 `8W` 为基准宽度，按文字宽度扩展并靠右对齐。按下时显示灰框并加深底色，等待期间保留浅灰框和灰灯，确认后显示绿灯 |
| 列间距 | `settingsColumnGap` 为 `0.5W`。确认提示与左侧参数名对齐，刷新按钮位于确认提示右侧。右侧索引列按最宽提示统一列宽，各行“索引”文字左对齐。空间不足时索引移至下一行的右侧 |
| 参数字体 | 资源字体 `QGC Camera Sans`，数值/参数名/操作采用分层字重，说明与单位使用应用字体 |
| 菜单与滚动 | 下拉菜单限于内容区，父页滚动时关闭菜单，保留编辑草稿 |
| 相机与测距参数 | 只写参数在设置成功后亮绿灯。可回读参数在回读验证通过后亮绿灯，ISO 以成功读回实际感光度为准。重新编辑、提交失败或载荷离线时恢复灰灯 |
| 三轴速度与设备校时 | 三轴速度写入本地 Fact 并核对数值后亮绿灯。机载电脑和载荷设备按各自的校时回执独立亮灯 |

<a id="rouke-parameters"></a>

#### 3.4.4 相机与测距参数的读写字段

[RoukePayloadController.cc](custom/src/Gimbal/RoukePayloadController.cc) 的 `kCameraParameters` 定义 11 项参数的命令名、数值字段、上下限和读取方式。下表的读写字段都在 JSON 的 `data` 中。`INT_MAX=2147483647` 表示程序接受的整数上限。

| 参数键 / 页面 | SET 命令与字段 | 设置值域及索引含义 | GET 请求 / 回读值 |
|---|---|---|---|
| `iso` / 相机 | `lr1_iso`，`action=1,value=n` | `n=0…34`，ISO 设置编码 | `lr1_iso`，`action=0,value=0`，回读实际 ISO 整数 0…INT_MAX，如 1600 |
| `whiteBalance` / 相机 | `lr1_white_balance`，`action=1,value=n` | `n=0…14`，白平衡索引 | `action=0,value=0` 查询。输入框初始留空，收到成功应答后按 `data.value` 填入当前索引，包括 0 |
| `focusMode` / 一级栏与相机参数页 | `lr1_focus_mode`，`mode=n` | 参数页提供 0 `AF_S`、1 `AF_A`、2 `AF_C`、3 `DMF`、4 `MF`（默认）。一级栏使用 0 和 4 | 仅写，成功后补读 `focusValue` |
| `shutterSpeed` / 相机 | `lr1_shutter_speed`，`shutter_speed=n` | 协议索引 0～54。设置页使用 52、53、54，默认 1/4000 秒（52） | 仅写 |
| `focusValue` / 相机 | `lr1_focus_value_set`，`value=n` | 代码接受整数 0…INT_MAX，对焦位置原始值 | `lr1_focus_value_get`，`data={}`，回读 `value` |
| `aperture` / 相机 | `lr1_aperture`，`aperture_index=n` | 索引 0～22，对应 F/1.8～F/22 共 23 档，默认 F/3.5（6） | 仅写 |
| `imageQuality` / 相机 | `lr1_image_quality`，`quality=n` | 1 Light，2 Standard，3 Fine，4 Extra fine | 仅写 |
| `imageSize` / 相机 | `lr1_image_size`，`operate=1,size=n` | 0 L/大，1 M/中，2 S/小，3 VGA | `lr1_image_size`，`operate=0,size=0`，回读 `size` |
| `photoMode` / 一级栏与测距拍照页 | `lr1_photo_mode`（3.1.4），`mode=n` | 0 手动拍照（默认），1 TOF 触发拍照 | 写入成功后确认，TOF 拍照完成后保持 1 |
| `triggerPhoto` / 一级栏与测距拍照页 | `lr1_trigger_photo`（3.1.5），`enable=n` | 0 关闭（默认），1 开启 | 写入成功后确认。收到 [3.1.30 完成推送](#rouke-tof) 后更新为 0 |
| `distanceThreshold` / 测距 | `lr1_distance_threshold`，`distance_cm=n` | 协议范围 30～15000 cm。设置页允许 20.01～150 m，默认 80 m（8000 cm） | 仅写 |

**ISO 设置编码和实际感光度。** 输入框接受 0～34 的设置编码。设备回报 ISO 1600 时，确认区显示 1600。`syncReportedValueToDraft=false` 让输入框保留用户填写的编码。写后读到有效的实际感光度时，状态进入 `reported`。

**快门速度（M400 3.1.18）。** [RoukeCameraSettings.qml](custom/src/FlightDisplay/RoukeCameraSettings.qml) 通过 `defaultValue=0x34` 预选 1/4000 秒。点击“应用”后，`setCameraParameter()` 将选中项的整数索引写入 `shutter_speed`。成功回执到达后，确认区显示索引和快门速度。

| 下拉选项 | 协议索引 | JSON 发送值 |
|---|---|---|
| 1/4000 | `0x34` | `52` |
| 1/6000 | `0x35` | `53` |
| 1/8000 | `0x36` | `54` |

**光圈（M400 3.1.23）。** 设置页默认选择 F/3.5，点击“应用”时发送 `aperture_index=6`。收到成功回执后，确认区显示“已确认：6 · F/3.5”。[RoukeCameraParameter.qml](custom/src/FlightDisplay/RoukeCameraParameter.qml) 在光圈框下方展开三行 `ListView`，定位到所选光圈。可上下滑动或滚动鼠标滚轮浏览 23 档光圈。下方空间不足时，`makeRoomBelow()` 先上移相机表单，再展开列表。

| 索引 | 光圈 | 索引 | 光圈 | 索引 | 光圈 |
|---|---|---|---|---|---|
| 0 | F/1.8 | 8 | F/4.5 | 16 | F/11 |
| 1 | F/2 | 9 | F/5 | 17 | F/13 |
| 2 | F/2.2 | 10 | F/5.6 | 18 | F/14 |
| 3 | F/2.5 | 11 | F/6.3 | 19 | F/16 |
| 4 | F/2.8 | 12 | F/7.1 | 20 | F/18 |
| 5 | F/3.2 | 13 | F/8 | 21 | F/20 |
| 6 | F/3.5 | 14 | F/9 | 22 | F/22 |
| 7 | F/4 | 15 | F/10 | | |

<a id="rouke-parameter-sync"></a>

#### 3.4.5 参数初始化、写后回读与草稿

**初始化。** 每个端点会话有三次自动读取机会，按 `iso → whiteBalance → focusValue → imageSize` 排队。跳过已确认项，合并重复读取请求，相机通道空闲后逐项发送。打开设置页直接显示会话缓存，不触发新一轮轮询。

| 事件 / 阶段位 | 调用入口 | 读取条件 |
|---|---|---|
| 有效配置启动 / `1` | Manager → `initializeCameraParameters()` | 初次配置可用时建立初始化队列 |
| Video 2 首次出帧 / `2` | `notifyVideoFrameReceived()` | 初始化已启用且该会话尚未消费首帧阶段 |
| 载荷通信就绪 / `4` | `_handleFrame()` → `_initializeParameterStage(4)` | 首次收到与配置地址码匹配的有效载荷业务帧 |

**手动读取。** 可读参数尚未确认、处于等待、离线或核对失败时显示读取按钮。端点可用且相机空闲时，点击调用 `requestCameraParameter(key)`。后端另提供 `refreshCameraParameters()` 将四项排队，`cancelCameraParameterRefresh()` 取消尚未发送的手动批量读取。

**写后回读。** 将图片大小改为“中”时，发送 `lr1_image_size`，`operate=1,size=1`。设置成功后再发 `operate=0,size=0` 查询。设备回报 `size=1` 时标记为 `verified`，回报 `size=0` 时确认区显示“大”，标记为 `mismatch`，并保留用户选择的“中”。

<a href="docs/assets/custom-development/diagrams/08-rouke-parameter-confirmation.svg"><img src="docs/assets/custom-development/diagrams/08-rouke-parameter-confirmation.svg" alt="载荷参数应用、写后回读与确认状态" width="50%" /></a>

| 事件 | `cameraParameters` 和 `cameraParameterVerification` 的变化 |
|---|---|
| 可读项提交并收到成功应答 | 从 `applying` 转为 `verifying`，保留上次报告值并强制补读一次。收到合法值后更新缓存和核对结果 |
| 仅写项收到成功应答 | 优先使用有效返回字段。缺少该字段时使用提交值。对焦模式修改成功后，撤销旧 `focusValue` 并补读 |
| 写入被明确拒绝 | 保留先前确认值和草稿，显示设备错误 |
| 写入超时或只发出部分分片 | 撤销该值的确认。一次对焦或对焦模式操作还会使旧 `focusValue` 失效 |
| 读取失败 | 保留最近确认值，写后核对标记为 `unverified` |
| 更换端点会话或重启应用 | 清空设备参数及核对缓存，重新执行初始化 |

**预设值与编辑草稿。** `RoukeCameraParameter.syncDraft()` 按设备确认值填充输入框。白平衡使用载荷回读的索引。快门、光圈、对焦模式、拍照模式、触发开关和触发距离阈值在首次确认前使用 `defaultValue` 预填，确认区显示“尚未确认”。点击“应用”后提交该项，确认成功后指示灯变绿。带有 `dirty` 标记的草稿在关页重开和离线时保留。下拉框保存协议索引，语言切换后按 `optionDraftValue` 恢复选项。

<a id="rouke-tof"></a>

#### 3.4.6 TOF 拍照模式与实时距离

**拍照模式与触发开关。** “测距拍照”页默认选择“手动拍照”和“关闭”，两项可分别点击“应用”。一级栏调用 `setPhotoCaptureMode(tofEnabled)`，先设置拍照模式（M400 3.1.4），收到成功应答后再设置触发开关（M400 3.1.5）。两个入口共用 `cameraParameters` 中的确认值。

| 操作或事件 | 拍照模式 `photoMode` | 触发开关 `triggerPhoto` | 一级栏高亮状态 |
|---|---|---|---|
| 点击“TOF” | `lr1_photo_mode`，`mode=1` | `lr1_trigger_photo`，`enable=1` | 在线且两项确认值为 `(1,1)` 时高亮“TOF” |
| 收到本轮拍照完成推送 | 保持 TOF 模式（1） | 确认关闭（0） | `(1,0)`，两个按钮均不高亮 |
| 点击“手动” | `lr1_photo_mode`，`mode=0` | `lr1_trigger_photo`，`enable=0` | 在线且两项确认值为 `(0,0)` 时高亮“手动” |

`photoCaptureModePending` 覆盖两次应答。等待确认期间、参数尚未确认或两项值不匹配时，两个按钮均不高亮。任一步被拒绝、返回值与目标不符、超时或端点重置，都会终止组合操作。已经确认的第一步保留。

**动态拍照完成推送（M400 3.1.30）。** 载荷完成一轮 3 次自动拍照后，向 QGC 推送一次 `push_takephoto_result`（`source=psdk`、`target=msdk`、`type=req`、`code=0`、`data={}`）。`RoukePayloadController::_handlePhotoCaptureResult()` 将 `triggerPhoto` 确认为 0，“测距拍照”页同步显示“关闭”。若本轮开启应答晚于完成推送到达，开关仍保持关闭。再次点击“TOF”时，QGC 重新发送 3.1.4，确认 `mode=1` 后再发送 3.1.5 开启下一轮拍照。

**拍照按钮。** 按钮要求相机已启用且在线。此时有两种情况可以拍照。一是控制端点可用，且相机命令与组合操作均空闲。二是本地保存已开启。`takePhoto()` 尝试发送 `lr1_take_photo`，本地开关开启时另行抓取 Video 2。拍照模式值不参与按钮判定。

**触发距离阈值（M400 3.1.8）。** 输入框默认显示 80 m，提示“索引 > 20 m”。输入值须大于 20 m 且不超过 150 m，最多保留两位小数。`RoukeCameraParameter` 将米数乘以 100 并取整，按厘米提交和核对回执。例如输入 80 m 时发送 `{"distance_cm":8000}`，确认区将厘米值除以 100 后显示“已确认：80 m”。

**实时距离。** QGC 接收由机载电脑转发给 `target=msdk` 的 `push_ranging_result`（M400 协议 3.1.31）。测距页显示最近一次有效推送，切页不发查询。

| 信封/字段 | 接受值 | 处理 |
|---|---|---|
| `cmd/source/target/type/code` | `push_ranging_result / psdk / msdk / req / 0` | 内层帧通过路由与地址码校验后处理 |
| `data.distance` | JSON 数值，非负整数，0…INT_MAX | 按米解释，写入 `tofDistanceMeters`，0 显示 `0 m` |
| 有效期 | 10 s | 每次合法推送续期，数值或有效性变化时发 `tofDistanceChanged` |
| 无数据/超时/禁用/换端点 | `tofDistanceKnown=false` | 显示框为空，单位 m 固定靠右，数值靠左 |

合法距离推送也会刷新载荷在线状态，但不结束相机命令的等待。

<a id="rouke-protocol"></a>

#### 3.4.7 MAVLink 消息 ID 53022 的封装与接收

`RoukeProtocol::encodeRequest()` 将请求编码成紧凑 UTF-8 JSON。默认目标为 `psdk`，机载电脑发现和校时使用 `osdk`。读取 ISO 的 JSON 共 110 字节，长度字段为 `6E 00`，内层帧共 117 字节。

```json
{"cmd":"lr1_iso","code":0,"data":{"action":0,"value":0},"msg":"","source":"msdk","target":"psdk","type":"req"}
```

```text
F0 E0 | JSON长度 LE16 | UTF-8 JSON | 00 | F1 E1
 2 B        2 B           N B      1 B   2 B
```

长度字段只计 JSON 字节，最大为 65535。内层帧总长为 `N+7`，校验占位字节固定为 `00`。解码检查帧头尾、长度、占位字节、UTF-8 和 JSON 结构，`type` 限 `req` 或 `ack`，`code` 限数字 0 或 1。

**外层消息布局。** `VK_PAYLOAD_DATA_RELAY`（ID 53022）使用 MAVLink 2，`CRC_EXTRA=37`，定义 payload 长度为 132 字节。发送 SYSID=255、COMPID=190，使用私有 MAVLink 序号/编解码状态。

| payload 偏移 | 字段 | 类型/长度 | 发送内容与接收规则 |
|---|---|---|---|
| 0～1 | `payload_addr` | uint16 LE | 当前 Fact 地址码，内层业务须匹配配置地址 |
| 2 | `reserve` | uint8 | 发送 0，接收记录该字段，不以其数值筛除消息 |
| 3 | `data_len` | uint8 | 本条有效字节数 1～128 |
| 4～131 | `data` | uint8[128] | 内层连续字节片段，发送时剩余数组补零 |

`splitFrame()` 以最多 128 字节顺序切分完整内层帧，每片编码为一条完整 MAVLink 2 消息、一个 UDP 数据报。各片直接延续内层字节流，无额外分片头，同一命令全部分片在一次调用内连续写出。MAVLink 2 采用标准尾零裁剪，实际线上 payload 长度可短于 132，标准解码恢复尾部零值。

**接收。** `_readDatagrams()` 解析 UDP 数据报，`_handleMessage()` 分流，`StreamDecoder::append()` 重组内层帧，`_handleFrame()` 按来源和命令分发。

| 检查项 | 接受条件 |
|---|---|
| UDP 及 MAVLink 2 | 来源 IP 等于配置值，端口为控制端口或 14603。只将格式和 CRC 有效的 `VK_PAYLOAD_DATA_RELAY`（ID 53022）交给业务处理 |
| 14603 端口 | 额外要求 SYSID=1、COMPID=192，内层只接受机载电脑的 `get_version` 和 `time_sync` 应答以及 `heartbeat` 请求 |
| 分片 | 按 `sourcePort + payload_addr + sysid + compid` 分流，最多 8 条。超过 3500 ms 无后续分片的缓存会在后续接收时清除 |
| 内层路由 | 地址码匹配、`target=msdk`。载荷消息来自 `psdk`。机载电脑消息来自 `osdk`，独立于载荷在线状态 |
| 应答关联 | 匹配命令名、等待中的操作和内层帧开始时记录的本地请求序号。校时额外匹配发送端口 |

本地序号不写入 JSON，用于匹配首个分片到达时已存在的请求。相机写命令超时或部分发送后，同名成功回执可能来自旧请求，控制器会保留结果不确定的标记。收到有效的参数读取回执后更新设备报告值。收发日志分类为 `gcs.custom.gimbal.rouke.trace` 和 `gcs.custom.gimbal.rouke.raw`，采集方式见 [第 4 章](#verification)。

<a id="rouke-commands"></a>

#### 3.4.8 相机命令、录像与 SD 状态

相机参数、图像源、对焦、焦距存储、拍照、录像和程序控制共用相机通道，同一时刻只能等待一条相机命令的应答。相机命令、回中、SD 查询和每个校时目标各自等待应答，单次限时均为 3500 ms。速度刷新独立发送。

| 功能 / 方法 | 命令与 `data` | 成功确认及状态 |
|---|---|---|
| 视角切换 / `setView()` | `lr1_switch_view`，`view_type=4` 选择 LR1，`view_type=5` 选择 OV2735 | 成功 ACK 将请求中的 `view_type` 写入 `viewType`，并将 `viewKnown` 设为 `true` |
| 对焦模式（M400 3.1.9） / `toggleFocusMode()`、`setCameraParameter()` | `lr1_focus_mode`，一级栏发送 `{"mode":0}` 或 `{"mode":4}` | 成功 ACK 携带 `mode` 时核对提交值，`data={}` 时按本次请求确认。更新 `focusMode` 后清除旧焦距值，排队发送 `lr1_focus_value_get` |
| 一次对焦（M400 3.1.10） / `autoFocus()` | `lr1_focus`，`{}` | 成功 ACK 后清除旧焦距值，排队发送 `lr1_focus_value_get`，将回读的 `data.value` 写入 `focusValue` |
| 存储焦距值（M400 3.1.19） / `saveFocusValue()` | `lr1_save_focus_value`，`{}` | 载荷将当前手动对焦焦距值写入文件。收到载荷发给 QGC 的同名回执（`type=ack`、`code=0`、`data={}`）后确认存储成功 |
| 拍照 / `takePhoto()` | `lr1_take_photo`，`{}` | 成功 ACK 增加设备照片计数，Manager 同时管理 Video 2 本地照片 |
| 录像 / `setRecording()` | `lr1_record`，`action=0` 开始、`1` 停止 | ACK 更新 `recording/recordingKnown`，本地录像有独立接收器状态 |
| 三轴速度 / `sendGimbalSpeed()` | `gimbal_speed_ctrl`，`yaw_speed/pitch_speed/roll_speed` | 0 停轴，±35～±525，拒绝应答触发输入取消 |
| 角度回中 / `centerGimbal()` | `gimbal_center`，`{}` | 匹配成功 ACK 后 `gimbalCenterStatus=success`，显示“回中指令已确认” |
| SD 查询 / `requestSdCardStatus()` | `get_sdcard_capacity`，`{}` | 校验 `total_capacity/free_capacity` 后更新卡状态 |
| 退出程序 / `exitPayloadProgram()` | `program_exit`，`{}`，目标 psdk | 当前请求成功 ACK 后显示“退出指令已确认” |
| 重启程序 / 后端接口 | `program_restart`，`{}`，目标 psdk | 与退出共用相机事务，设置页无此按钮 |

**录像按钮。** `recordingStopRequired` 决定下一次点击的方向。设备开始请求发出或本地开始录制后，下一次点击请求停止。相机命令尚未结束时，停止请求排到当前命令之后，已在等待停止时不重复提交。控制器按 `IP:端口/payload_addr` 在内存中保存远端待停止标记，同一目标重连后继续生效。设备确认录制或本地实际采集时，`recordingSessionCapturing=true`，图标变红并开始计时。Video 2 文件收尾见 [3.5](#media)。

**SD 卡。** 配置可用时立即查询，随后每 10 s 查询一次。应答须满足 `code=0`，容量为整数，`total_capacity>0` 且 `0≤free_capacity≤total_capacity`，才确认已插卡。确认最多保留 25 s，单次查询超时、数据非法或载荷离线时提前清除。

**退出程序。** 提交后清空待发参数读取队列，标记初始化的三个阶段已完成，暂停载荷自动校时。仍可手动读取参数。状态从 `pending` 变为 `success`、`failed`、`timeout` 或 `uncertain`。载荷心跳静默至少 10 s 后重新出现，进入新周期并解除暂停。

<a id="rouke-time"></a>

#### 3.4.9 机载电脑和载荷设备校时

`time_sync` 从 `QDateTime::currentDateTime()` 取本机时间，发送 `year/month/day/hour/minute/second` 六个整数，年份范围为 1～9999。界面额外记录时区。机载电脑和载荷可同时校时，每次请求固定目标、端口和本地序号，互不占用相机通道。

**手动校时按载荷通信选路。** 端点可用后开始 10 s 载荷检测。有效 PSDK 帧将机载电脑端口设为控制端口。初次检测超时或载荷离线时改用 14603。按钮需端点可用且本目标没有待确认请求，机载电脑还要等 `routeReady=true`。路由变化只影响后续请求。

| 目标 | 请求 `target` | 发送路由 | 接受的成功回执 |
|---|---|---|---|
| 载荷设备 | `psdk` | `roukeUdpHost:roukeUdpPort`，默认 `192.168.144.110:8888` | `source=psdk,target=msdk,type=ack,cmd=time_sync,code=0` |
| 机载电脑，载荷在线 | `osdk` | `roukeUdpHost:roukeUdpPort`，默认 `192.168.144.110:8888` | `source=osdk,target=msdk,type=ack,cmd=time_sync,code=0` |
| 机载电脑，载荷离线 | `osdk` | `roukeUdpHost:14603`，默认 `192.168.144.110:14603` | `source=osdk,target=msdk,type=ack,cmd=time_sync,code=0`，外层 SYSID=1、COMPID=192，来源端口 14603 |

**自动校时按心跳选路。** `enableStartupTimeSync()` 启用发现后，端点可用时立即发两条 `get_version`，随后每 5 s 各发一次。自动任务要求独立的 OSDK 心跳。`get_version` 回执确认请求可达，`heartbeat` 请求用来建立每台设备的校时周期。

| 发现请求 | 接收源及心跳条件 | 用途 |
|---|---|---|
| `target=osdk` → `roukeUdpHost:14603`，默认 `192.168.144.110:14603` | 14603 返回 `VK_PAYLOAD_DATA_RELAY`（ID 53022），SYSID=1、COMPID=192，内层 `source=osdk,target=msdk,type=req,cmd=heartbeat,code=0` | 向独立服务登记 QGC 回复端口，并以持续 OSDK 心跳建立机载电脑通信周期 |
| `target=psdk` → `roukeUdpHost:roukeUdpPort`，默认 `192.168.144.110:8888` | 内层 `source=psdk,target=msdk,type=req,cmd=heartbeat,code=0`，地址码匹配 | 登记路由返回端点，并建立载荷通信周期 |

<a href="docs/assets/custom-development/diagrams/09-device-time-sync.svg"><img src="docs/assets/custom-development/diagrams/09-device-time-sync.svg" alt="机载电脑与载荷设备自动校时" width="50%" /></a>

每台设备独立维护 `cycle`、`lastSeen` 和 `submitted`，状态定时器每秒检查一次。首次收到 OSDK 心跳时开始观察 PSDK 心跳，持续心跳只延长在线时间。

| 心跳与提交状态 | 自动操作 |
|---|---|
| OSDK 上线且 PSDK 已在线，或 10 s 内收到 PSDK 心跳 | 通过控制端口分别向两台设备提交该周期尚未发出的校时 |
| OSDK 持续在线，10 s 后仍无 PSDK 心跳 | 机载电脑经 14603 校时，载荷等待上线 |
| 机载电脑已提交，载荷随后上线 | OSDK 心跳仍有效时，只补发载荷校时 |
| 某目标心跳静默至少 10 s 后恢复 | 该目标进入新周期，重新获得一次自动提交机会 |
| 自动发送失败、被拒绝或超时 | 本周期仍记为已提交，可手动重试。手动校时不改变自动提交标记 |

**结果。** 3500 ms 内收到目标、端口和序号均匹配的成功应答时显示绿色确认。发送失败或设备拒绝为 `failed`，未收到匹配应答为 `timeout`。`submitted` 仅表示已尝试自动提交。

<a id="rouke-rc-channels"></a>

#### 3.4.10 CH11～CH14 的量程、方向与解锁

`UniRcChannelController::_handleChannelPacket()` 从 [UniRC SDK](#unirc) 的 16 路数组读取下标 10～13，经 `RoukeControlManager::updateUniRcGimbalChannels()` 传给 `RoukeGimbalController::updateChannels()`。下表使用 SDK 原始整数，区间包含两端。CH11、CH12、CH13 须在同一帧同时处于中位才能解锁速度控制。

| 通道／下标 | 功能与量程 | 低值区 | 中位或过渡区 | 高值区 | 默认值与方向 |
|---|---|---|---|---|---|
| CH11／10 | yaw 偏转，900～2100，标称 1050～1950 | 900～1399 负速度 | 1400～1600 停轴，中心 1500 | 1601～2100 正速度 | `yaw_speed` 上限 350（10 档）。`roukeYawReversed=false`，设为 true 后交换正负方向 |
| CH12／11 | pitch 俯仰，900～2100，标称 1050～1950 | 900～1399 负速度 | 1400～1600 停轴，中心 1500 | 1601～2100 正速度 | `pitch_speed` 上限 105（3 档）。`roukePitchReversed=false`，设为 true 后交换正负方向 |
| CH13／12 | roll 横滚，900～2100，标称 1050～1950 | 900～1399 正速度 | 1400～1600 停轴，中心 1500 | 1601～2100 负速度 | `roll_speed` 上限 350（10 档），固定反向。拨轮回位只停止横滚 |
| CH14／13 | 角度回中，900～2100 | 900～1250 松开 | 1251～1749 保持按键状态 | 1750～2100 按下 | 初始等待松开，按下沿触发一次 `gimbal_center`。持续按住不重发，下一次须先松开 |

**回中按钮独立解锁。** 端点可用且三轴数值均有效时，先检查 CH14，再检查三轴是否已解锁。CH14 单独越界只复位按钮。任一速度轴越界会取消整组输入，三轴重新等待中位，按钮重新等待松开。

<a href="docs/assets/custom-development/diagrams/10-rouke-gimbal-channels.svg"><img src="docs/assets/custom-development/diagrams/10-rouke-gimbal-channels.svg" alt="Rouke 三轴速度与回中控制链路" width="50%" /></a>

<a id="rouke-speed-mapping"></a>

#### 3.4.11 三轴速度归一化、离散档位与方向

三轴上限可在“应用设置 → 飞行视图 → Rouke”或“Rouke 相机栏 → 设置 → 控制”编辑。前者结束编辑时提交，后者点击“应用”或按回车提交。两处绑定同一组 Fact，`_gimbalSettingsChanged()` 更新控制器。

| 通道与上限 Fact | 可输入的协议值 | 首次创建 Fact 的默认值 | 已保存值低于 35 时的回退值 |
|---|---|---|---|
| CH11 `roukeYawSpeedLimit` | 35～525 的整数，步长 35 | 350（10 档） | 350（10 档） |
| CH12 `roukePitchSpeedLimit` | 35～525 的整数，步长 35 | **105（3 档）** | **175（5 档）** |
| CH13 `roukeRollSpeedLimit` | 35～525 的整数，步长 35 | 350（10 档） | 350（10 档） |

[GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json) 定义首次创建 Fact 的默认值。[RoukeGimbalSpeed.h](custom/src/Gimbal/RoukeGimbalSpeed.h) 定义已保存数值低于 35 时使用的回退值。`normalizeLimit()` 将高于 525 的值限制到 525，范围内按整数除法 `value/35*35` 向下取整。例如输入 40 时，Fact 可保存 40，控制上限为 35，下次创建设置对象时持久值也归一为 35。速度字段使用带符号的协议值，0 表示停轴，每 35 对应一档，最多 15 档。

**行程映射。** 令 `v` 为有效通道值，`L` 为归一化上限，`N=L/35`。yaw 和 pitch 默认 `r=1`，开启反向后为 −1。roll 固定 `r=−1`。

```text
若 1400 ≤ v ≤ 1600：speed = 0
否则：
    offset = clamp(v, 1050, 1950) - 1500
    level  = max(1, qRound((abs(offset) - 100) × N / 350.0))
    speed  = sign(offset) × level × 35 × r
```

`qRound` 对这里的非负数按最近整数取整，恰好半档时向上取整。中位区外至少输出一档，两侧超出标称行程的有效输入按满杆计算。例如三轴解锁后都拨至 1775，默认配置下依次得到第 5、2、5 档，对应 `gimbal_speed_ctrl` 的 `data` 字段为下列三个速度值。

```json
{"yaw_speed":175,"pitch_speed":70,"roll_speed":-175}
```

**CH11、CH13 默认 10 档的完整区间。** 各区间包含两端，yaw 未开启反向，roll 固定反向。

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

**CH12 默认 3 档的完整区间。** 下表按 pitch 未反向计算，修改速度上限后按公式重新分配各档区间。

| 档位 / 幅值 | 低端通道区间及输出 | 高端通道区间及输出 |
|---|---|---|
| 1 / 35 | 1226～1399 → -35 | 1601～1774 → +35 |
| 2 / 70 | 1109～1225 → -70 | 1775～1891 → +70 |
| 3 / 105 | 900～1108 → -105 | 1892～2100 → +105 |
| 停转 / 0 | 1400～1600 → 0 | 1400～1600 → 0 |

<a id="rouke-gimbal-transactions"></a>

#### 3.4.12 三轴刷新、停轴及回中事务

`gimbal_speed_ctrl` 在一条请求中携带三轴最新速度。`sendGimbalSpeed()` 检查各字段为 0 或绝对值 35～525 的整数，再按 35 的整数倍向零取整。速度和回中请求均使用 `source=msdk,target=psdk,type=req`，封装为 `VK_PAYLOAD_DATA_RELAY`（ID 53022）发往控制端口，默认 `192.168.144.110:8888`，地址码为 0。

| 触发事件 | 发送与状态变化 |
|---|---|
| 已解锁且至少一轴离开中位 | 刷新定时器未运行时立即发送，之后每 50 ms（20 Hz）合并发送三轴最新值 |
| 一轴回中 | 该轴字段归零，其他轴继续按当前值输出 |
| 三轴回中且此前有运动 | 端点可用时立即发一条全零请求，随后每 50 ms 最多补发两条。新运动会取消剩余补发 |
| 任一速度轴越界、350 ms 未更新、应用转后台、传输或配置切换、速度发送失败或设备拒绝 | `cancel()` 停止周期运动，端点可用时执行停轴流程。三轴和回中按钮重新等待解锁 |
| CH14 按下沿或界面回中 | 取消延迟补发，必要时先发全零。若仍可能在运动且停轴发送失败，则回中失败。否则发送一次 `gimbal_center`，`data={}` |
| 等待回中 | 暂停非零速度，收到应答或等待 3500 ms 后结束。下一轮速度控制须重新收到三轴同时中位的样本 |

回中成功应答表示设备已接受命令。超时后若收到序号仍匹配的迟到应答，界面会更新确认状态，`gimbalCenterFinished` 只发一次。CH14 始终请求回中，与 [CH10 回中／俯视交替](#a8-rc-channels) 各自维护状态。

<a id="rouke-source-files"></a>

#### 3.4.13 源码入口

| 文件 | 具体实现入口 |
|---|---|
| [GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json)、[GimbalControlSettings.cc](custom/src/Gimbal/GimbalControlSettings.cc) | 端点、地址码、速度默认值/范围、反向与上限归一化 |
| [RoukeCameraControl.qml](custom/src/FlightDisplay/RoukeCameraControl.qml) | 一级栏视角与对焦模式切换、一次对焦、焦距存储、拍照、单按钮录像及 TOF／手动拍照选择 |
| [RoukeCameraSettings.qml](custom/src/FlightDisplay/RoukeCameraSettings.qml)、[RoukeCameraParameter.qml](custom/src/FlightDisplay/RoukeCameraParameter.qml) | 四页导航、共享列宽、草稿/确认值、读写及校时/退出控件 |
| [RoukeControlManager.h](custom/src/Gimbal/RoukeControlManager.h)、[RoukeControlManager.cc](custom/src/Gimbal/RoukeControlManager.cc) | 向 QML 提供 `toggleFocusMode()`、`setCameraParameter()`、`autoFocus()` 和 `saveFocusValue()`，处理 Fact 监听、参数读取、SD 轮询及 Video 2 媒体绑定 |
| [RoukePayloadController.cc](custom/src/Gimbal/RoukePayloadController.cc) | `kCameraParameters`、`_writeCommand()`、`_readDatagrams()`、`_applyParameterAck()`、`_scheduleStartupTimeSync()` 和各事务状态 |
| [RoukeProtocol.cc](custom/src/Gimbal/RoukeProtocol.cc) | `encodeRequest()`、`splitFrame()`、`StreamDecoder` |
| [RoukeGimbalController.cc](custom/src/Gimbal/RoukeGimbalController.cc)、[RoukeGimbalSpeed.h](custom/src/Gimbal/RoukeGimbalSpeed.h) | 三轴速度、固定 roll 反向、中位解锁、停止与回中 |
| [RoukeRawMavlinkTrace.h](custom/src/Gimbal/RoukeRawMavlinkTrace.h) | `VK_PAYLOAD_DATA_RELAY`（ID 53022）原始样本、分段 HEX 与接收统计 |
| [CustomPlugin.cc](custom/src/CustomPlugin.cc)、[DualVideoManager.cc](custom/src/VideoManager/DualVideoManager.cc) | 对象组装、Video 2 接收器和首帧/媒体回调 |
| [CustomOverrides.cmake](custom/cmake/CustomOverrides.cmake)、[MAVLink/CMakeLists.txt](custom/src/MAVLink/CMakeLists.txt) | 选择团队 MAVLink 头文件版本。编译期断言核对 `VK_PAYLOAD_DATA_RELAY`（ID 53022）的 ID、CRC 和布局 |

---

<a id="media"></a>

### 3.5 双路本地照片、录像与 Android 图库

<a id="media-sources"></a>

#### 3.5.1 设备 SD 与本地视频来源

`GimbalControlManager` 绑定 Video 1，`RoukeControlManager` 绑定 Video 2。PIP 交换只改变显示位置。例如 A8 在辅窗时，手动选择 A8 拍照，抓取的仍是 Video 1。

| 操作支路 | A8 | Rouke | 文件来源及完成依据 |
|---|---|---|---|
| 设备 SD 拍照 | SIYI `0x0C=00` | `lr1_take_photo` | 设备侧生成图像，以设备协议回应更新操作状态 |
| QGC 本地照片 | 主路视频项 `grabToImage()` | 第二路视频项 `grabToImage()` | RTSP 解码画面，JPEG 原子写入成功后更新本地状态 |
| 设备 SD 录像 | SIYI `0x0C=02` 与状态回读 | `lr1_record` | 设备自身录制，通过相应设备协议更新状态 |
| QGC 本地录像 | Video 1 接收器的压缩码流 | Video 2 接收器的压缩码流 | 接收器录像分支重封装文件，封装结束后发布图库 |

“应用设置 → 视频 → 本地视频存储”同时控制两路本地保存。开启后，每次拍照或录像分别尝试设备 SD 和本地操作，各自报告结果。本地文件来自接收的视频流，画质受视频源限制。关闭开关会结束本地录像请求，设备 SD 操作仍可继续。

<a href="docs/assets/custom-development/diagrams/11-local-media-pipeline.svg"><img src="docs/assets/custom-development/diagrams/11-local-media-pipeline.svg" alt="相机文件生成与本地图库发布" width="50%" /></a>

<a id="media-settings"></a>

#### 3.5.2 设置键、默认格式与保存目录

两路读取同一组 `VideoSettings`。格式索引对应 `VideoReceiver::FILE_FORMAT`。

| 设置键 | 类型 | Desktop 默认 | Mobile 默认 | 范围 / 实现语义 |
|---|---|---|---|---|
| `GimbalControl/localMediaStorageEnabled` | bool | true | true | 两路本地媒体共同启停 |
| `Video/recordingFormat` | uint32 枚举 | 0 | 0 | 0=MKV，1=MOV，2=MP4，实际扩展名为 `.mkv/.mov/.mp4` |
| `Video/enableStorageLimit` | bool | false | true | 开启历史本地录像容量清理 |
| `Video/maxVideoSize` | uint32，MB | 10240 | 2048 | 最小 100，计算字节数时乘以 `1024×1024` |

桌面端使用 `AppSettings` 的保存目录。Android 按所选存储卷和 `QCoreApplication::applicationName()` 生成目录，下表以产品名 `Custom-QGroundControl` 为例。暂存目录不可用时回退到 `photoSavePath()` 或 `videoSavePath()`。

| 平台 / 文件阶段 | 目录与命名 | 代码落点 |
|---|---|---|
| Desktop 照片 | `AppSettings::savePath()/Photo` | Manager 创建并检查可写目录 |
| Desktop 录像 | `AppSettings::savePath()/Video` | Manager 向 receiver 提供完整输出路径 |
| Android 暂存 | 所选卷应用外部目录下 `Custom-QGroundControl/Staging/Photo` 或 `Video` | `AndroidMediaLibrary::mediaStagingDirectory()` |
| Android 公共照片 | `Pictures/Custom-QGroundControl/` | Java 发布目标与 MediaStore 条目 |
| Android 公共录像 | `Movies/Custom-QGroundControl/` | Java 发布目标与 MediaStore 条目 |

| 相机 | 照片文件名 | 录像文件名 |
|---|---|---|
| A8 | `yyyy-MM-dd_hh.mm.ss.zzz_local_NNN.jpg` | `yyyy-MM-dd_hh.mm.ss.zzz_local_NNN.ext` |
| Rouke | `Rouke_yyyy-MM-dd_hh.mm.ss.zzz_local_NNN.jpg` | `Rouke_yyyy-MM-dd_hh.mm.ss.zzz_local_NNN.ext` |

时间取 QGC 本机时间，精确到毫秒。每路照片请求和录像分段分别计数，`NNN` 至少三位，不足补零。`ext` 由 `recordingFormat` 决定。

<a id="media-photos"></a>

#### 3.5.3 本地照片的像素尺寸与异步写入

`_captureLocalVideoFrame()` 要求本路正在解码、视频项宽高为正、窗口有效且保存目录可写。每路一次只接受一个抓图任务。程序在发起抓图时固定文件名、请求序号和目标尺寸。

| 相机 | 源尺寸选择顺序 | JPEG 输出尺寸 |
|---|---|---|
| A8 | Video 1 协商尺寸 → `VideoManager::videoSize()` → 视频项隐式尺寸 → 视频项渲染像素尺寸 | 有效卡录尺寸优先，否则使用源尺寸。例如拉流为 720P、卡录为 1080P 时输出 1920×1080，细节仍来自 720P 视频 |
| Rouke | Video 2 协商尺寸 → 视频项隐式尺寸 → 视频项渲染像素尺寸。跳过不符合限制的候选值 | 使用源尺寸。长边≤4096、短边≤2160、总像素≤8,847,360，无可用尺寸时抓图失败 |

1. `captureGeometry()` 将源图等比缩放到目标框内，得到 `contentPixelSize`。宽高分别除以窗口设备像素比（DPR）并四舍五入，每维至少 1 个逻辑像素。
2. `QQuickItem::grabToImage()` 异步抓取本路画面，等待 `ready` 最多 5 s。抓图对象随窗口管理，请求序号和对象身份用于过滤超时或切换视频项后的旧回调。
3. 每路单独的照片工作线程调用 `prepareImageForSaving()` 校正 DPR 舍入，宽高比不一致时居中补黑边。`QImageWriter` 按质量 100 编码 JPEG，`QSaveFile::commit()` 原子提交后更新本地计数，Android 再排队发布。

<a id="media-recordings"></a>

#### 3.5.4 本地录像的启动、停止与断流恢复

两路分别调用 `VideoReceiver::startRecording(outputFile, format)`。`GstVideoReceiver::_makeFileSink()` 将压缩码流重新封装到所选容器。使用原生 H.265 byte-stream 路径且已确认编码为 H.265 时，录像分支增加 `h265parse`，设置 `config-interval=-1`，与封装器协商 hvc1／hev1。显示分支保持原配置。

| 阶段 | 状态与判断依据 |
|---|---|
| 启动请求 | 保存本地录制意图、输出文件名和待确认的文件主名，置 `startPending`。启动结果须与本路请求匹配 |
| 录制中 | 区分由本路启动的录像和实际录制状态。设备或本地任一路确认采集时，`recordingSessionCapturing` 驱动界面计时 |
| 停止请求 | 置 `stopPending`。`onStopRecordingComplete(STATUS_OK)` 只表示停止请求被接受。录像分支关闭并报告停止后，才将成品交给图库 |
| 启动结果迟到 | 已取消请求仍保留文件标识。匹配的启动成功结果到达时，若录制意图已取消，则补发停止 |

<a href="docs/assets/custom-development/diagrams/12-recording-lifecycle.svg"><img src="docs/assets/custom-development/diagrams/12-recording-lifecycle.svg" alt="本地录像生命周期与成品发布" width="50%" /></a>

**A8 停止权。** `GimbalMediaSessionPolicy::localAction()` 依据录制意图、开关及接收器状态选择 `StartOwned`、`ConfirmOwned` 或 `StopOwned`。原生入口已启动的录像只由 A8 观察，`AdoptExternal` 和 `ReleaseExternal` 不转移停止权。

**Rouke 文件收尾。** 同一接收器发出 `recordingChanged(false)` 后，`_finishLocalRecording()` 检查文件存在且非空，再提交发布。更换接收器时断开旧对象回调，`finalizeDetachedLocalMedia()` 在旧对象释放后处理遗留成品。

| 事件 | A8／Video 1 | Rouke／Video 2 |
|---|---|---|
| 启动等待 | 3000 ms | 3000 ms |
| 停止等待 | 每轮 5000 ms，仍在录制时最多补发一次，第二轮超时后报告错误并恢复录制状态显示 | 每轮 5000 ms，仍持有接收器录像时继续发停止请求，直至收到结束通知 |
| 视频断流 | 保留有效录制意图，流恢复且上一段收尾后新建文件 | 清除本地录制意图，结束当前文件。流恢复后由用户重新启动 |
| 视频仍在接收，录像意外结束 | 阻止立即重启，等待用户操作或新视频会话 | 按接收器回调结束当前文件，不自动启动下一段 |
| 关闭再开启本地保存 | 关闭时停止本路录像。重新开启时，如仍有录像请求，重新检查启动条件 | 关闭时清除录制意图并停录。重新开启后等待新的录像操作 |

应用退出时，两路 `shutdownLocalMedia(true)` 各自最多等待 3000 ms 处理录像收尾，再等待本路照片线程结束。Android 的每次公共媒体发布队列等待上限为 120 s。

<a id="media-publication"></a>

#### 3.5.5 Android 图库发布与重启恢复

`AndroidMediaLibrary` 通过 JNI 调用 `QGCCustomMediaLibrary`。Java 的单线程 `PUBLICATION_EXECUTOR` 串行处理发布和容量清理，按源路径合并重复发布请求。

| 阶段 | Android 10 及以上（API 29+） | 较低 API |
|---|---|---|
| 创建目标 | 创建或恢复 MediaStore 条目，填写 `MIME_TYPE`、`RELATIVE_PATH`，设置 `IS_PENDING=1` | 在公共 Pictures 或 Movies 目录创建文件 |
| 复制并公开 | 复制成品并核对字节数，清除 `IS_PENDING` | 复制成品，调用 `scanFileAndWait()` 等待 MediaScanner 建立索引 |
| 登记与清理 | 记录已发布 URI 后清理暂存源 | 记录公共文件 URI，清理暂存源及旧索引 |

**重启恢复。** 发布日志区分待发布 URI、已发布 URI 和待清理源文件。`recoverStalePendingPublicationsOnce()` 恢复中断的发布。启动时 `registerExistingLocalMediaFiles()` 扫描以下路径，将符合本地命名规则的照片和录像重新交给发布队列。

- 各已挂载卷 `getExternalFilesDirs(null)` 下的 `Custom-QGroundControl/Staging/Photo` 和 `Custom-QGroundControl/Staging/Video`。
- 各已挂载卷 `getExternalMediaDirs()` 下的旧目录 `Custom-QGroundControl/Photo` 和 `Custom-QGroundControl/Video`。
- `AppSettings::photoSavePath()` 和 `AppSettings::videoSavePath()`。

<a id="media-cleanup"></a>

#### 3.5.6 录像容量清理与源码入口

两路共用录像容量设置，**清理由 A8 启动新录像分段时触发**。Rouke 单独开始录制时不调用 `cleanupOldLocalVideos()`。开启容量限制后，统计总量达到 `maxVideoSize × 1024 × 1024` 字节就从旧到新清理。照片和未发布的 Android 暂存文件不参与清理。

| 平台 | 统计与删除范围 |
|---|---|
| 桌面端 | 统计保存目录中可读写、非符号链接的 MKV、MOV、MP4 文件。只删除文件名以 `_local_`、至少三位数字和对应扩展名结尾的录像，按修改时间从旧到新处理 |
| Android | 在发布队列中检查本次安装登记的公共录像 URI，只清理可访问且名称、Movies 子目录均匹配的录像，按加入图库的时间从旧到新处理 |

| 功能定位 | 源码入口 |
|---|---|
| 开关及原生视频设置 | [VideoSettings.qml](custom/src/UI/AppSettings/VideoSettings.qml)、[GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json)、[Video.SettingsGroup.json](src/Settings/Video.SettingsGroup.json) |
| 两路媒体编排、文件命名与退出 | [GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc)、[RoukeControlManager.cc](custom/src/Gimbal/RoukeControlManager.cc) |
| 像素尺寸、DPR 与图像整理 | [GimbalPhotoCapturePolicy.cc](custom/src/Gimbal/GimbalPhotoCapturePolicy.cc)、[PulledVideoResolutionProbe.cc](custom/src/VideoManager/VideoReceiver/GStreamer/PulledVideoResolutionProbe.cc) |
| A8 会话策略 | [GimbalMediaSessionPolicy.cc](custom/src/Gimbal/GimbalMediaSessionPolicy.cc) |
| receiver 绑定、录像完成回调 | [CustomPlugin.cc](custom/src/CustomPlugin.cc)、[DualVideoManager.cc](custom/src/VideoManager/DualVideoManager.cc) |
| 录像分支 parser / mux / filesink | [GstVideoReceiver.cc](src/VideoManager/VideoReceiver/GStreamer/GstVideoReceiver.cc) 中的 `startRecording()`、`_makeFileSink()` |
| Android JNI 与发布队列 | [AndroidMediaLibrary.cc](custom/src/Android/AndroidMediaLibrary.cc)、[QGCCustomMediaLibrary.java](custom/android/src/org/mavlink/qgroundcontrol/QGCCustomMediaLibrary.java) |

---

<a id="gimbal"></a>

### 3.6 云台姿态、控制权与模式同步

<a id="gimbal-target"></a>

#### 3.6.1 顶部云台栏的操作对象

顶部云台栏跟随 `activeVehicle.gimbalController.activeGimbal`。切换右侧相机栏不改变 MAVLink 命令目标。Rouke 的 CH14 和右侧回中按钮走[载荷独立控制链路](#rouke-gimbal-transactions)。

| 操作 | 调用入口 | 控制权处理 |
|---|---|---|
| 顶部 Center、CH10 回中或俯视 | `GimbalCenterCoordinator::requestCenter()`、`requestNextCh10Action()` | 每次新请求都申请主控制权，等待本次命令成功且已持权。CH10 的按键阈值、手动姿态判定和交替规则见 [3.3.6 手动姿态检测与 CH10 交替](#a8-rc-channels) |
| 顶部 Tilt 90、Retract、Yaw Lock／Follow | `GimbalIndicator.qml` 的 `_dispatchOwnershipAction()` | 已持权时直接调用，未持权时申请一次，最多等 10 s。同一目标等待期间保留最后选择的动作 |
| Acquire／Release Control | `acquireGimbalControl()`、`releaseGimbalControl()` | 显式申请或释放主控制权 |
| Point Home | `activeVehicle.guidedModeROI(activeVehicle.homePosition)` | 向飞行器提交返航点作为兴趣点，跳过云台接管流程 |

新的协调器请求会清除顶部待执行动作，并通过 `CustomPlugin` 取消未完成的模式命令。顶部另选 Tilt 90、Retract 或模式操作时，QML 先取消协调器当前的姿态请求。

<a id="gimbal-ownership"></a>

#### 3.6.2 控制权反馈与命令参数

`GimbalController` 从 `GIMBAL_MANAGER_STATUS`（ID 281）读取 `primary_control_sysid` 和 `primary_control_compid`。两者与 QGC 的系统编号、组件编号都匹配时置 `gimbalHaveControl=true`。两者均非零且主控不是 QGC 时置 `gimbalOthersHaveControl=true`。

`Vehicle::sendMavCommand()` 用 `COMMAND_LONG`（ID 76）将下表命令发给云台管理组件，`param7` 为目标云台的 device ID。回执消息为 `COMMAND_ACK`（ID 77）。`Vehicle::mavCommandResult` 同时报告设备结果、本地发送失败和超时，调用方按飞行器、目标组件和命令编号匹配。

| 操作 | 命令名称与编号 | `param1`～`param6` |
|---|---|---|
| 申请或释放主控制权 | `MAV_CMD_DO_GIMBAL_MANAGER_CONFIGURE`（命令编号 1001） | 申请时 1、2 为 QGC SYSID、COMPID，释放时均为 −3。3、4 均为 −1，保留副控制者。5、6 为 NaN |
| 回中 | `MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000） | 1 为俯仰 0°，2 为机体相对偏航 0°。3、4 为 NaN。5 组合 `ROLL_LOCK`、`PITCH_LOCK`、`YAW_IN_VEHICLE_FRAME`。6 为 0 |
| 垂直俯视 90° | `MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000） | 1 为俯仰 −90°，2 为机体相对偏航 0°。3、4 为 NaN。5 组合 `ROLL_LOCK`、`PITCH_LOCK`、`YAW_IN_VEHICLE_FRAME`。6 为 0 |
| Lock／Follow | `MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000） | 1、2 为 NaN，3、4 均为 0。5 包含 `ROLL_LOCK`、`PITCH_LOCK`，Lock 另置 `YAW_LOCK`。6 为 0 |
| Retract | `MAV_CMD_DO_GIMBAL_MANAGER_PITCHYAW`（命令编号 1000） | 1、2 为当前俯仰角和机体相对偏航角。3、4 为 NaN。5 为 `GIMBAL_DEVICE_FLAGS_RETRACT`。6 为 0 |

<a id="gimbal-actions"></a>

#### 3.6.3 共享姿态请求的接管、预激活与确认

`_beginRequest()` 保存飞行器、云台控制器、活动云台、管理组件、动作、请求序号及 CH10 动作版本。顶部 Center 可以复用进行中的回中请求。CH10 仅在协调器空闲时启动新请求，并同步触发 [A8 Mini 1.0× 变倍](#a8-rc-channels)。持续按住、忙碌期间重复按下及回中预激活均不会追加变倍指令。

<a href="docs/assets/custom-development/diagrams/13-gimbal-ownership-center.svg"><img src="docs/assets/custom-development/diagrams/13-gimbal-ownership-center.svg" alt="共享云台姿态控制事务" width="50%" /></a>

| 协调器阶段 | 处理与完成条件 |
|---|---|
| `WaitingForOwnership` | 即使上次状态已显示持权，也要等本次命令 1001 被接受，且 `gimbalHaveControl && !gimbalOthersHaveControl` 成立 |
| `WaitingForPrimerAck` | 仅需预激活的回中请求进入此阶段。先发一个小幅俯仰目标，等待命令 1000 被接受 |
| `SettlingPrimer` | 等待 400 ms，再检查目标与控制权，随后发送最终回中 |
| `WaitingForFinalAck` | `_sendFinalCenter()` 或 `_sendPitch90()` 发出最终姿态后，最多等待 4 s。命令 1000 的 `ackResult=0` 且 `failureCode=0` 表示命令被接受。实际姿态由遥测更新 |

前三个阶段合计限时 10 s。命令被拒绝、目标切换或销毁、接管后失权、显式取消及超时都会结束请求，协调器回到 `Idle`。

**何时预激活。** 协调器按 `Vehicle SYSID:manager component:device ID` 保存标记。绑定云台或开始回中时尚未持权，或运行中发现失权，都会登记该目标。带标记的回中先取当前 pitch，非有限值按 0° 处理，再限制到 −90°～0°。pitch≤−2° 时加 1°，否则减 1°，机体相对偏航角设为 0°。最终回中成功后清除此标记。俯视跳过预激活。

<a id="gimbal-feedback"></a>

#### 3.6.4 A8 与其他云台的模式反馈

`GimbalModeController` 每 250 ms 检查连接、命令和样本时效。A8 模式样本有效期为 6 s，其他云台为 3.5 s，超时显示 `Unknown`。切换活动目标或反馈路径时，`_reset()` 递增 `sessionRevision`，清除样本并结束原命令。

| 设备与匹配条件 | 模式来源 |
|---|---|
| A8，飞行器组件为 1、管理组件为 1、device ID 为 154 | SIYI `0x0A` 运动模式，0 为 Locked、1 为 Follow、2 为 Fpv。须飞行器连接正常、A8 已启用且 SDK 在线，并且只有一架飞行器和一个云台。条件不满足时显示 Unknown |
| 其他集成云台，device ID 为 1～6 | `GIMBAL_DEVICE_ATTITUDE_STATUS`（ID 285）须来自活动系统的管理组件，消息内设备 ID 与目标一致。按 `YAW_LOCK` 位区分 Locked 和 Follow |
| 其他独立云台，device ID 大于 6 | `GIMBAL_DEVICE_ATTITUDE_STATUS`（ID 285）须来自活动系统，来源组件等于 device ID，消息内设备 ID 为 0。按 `YAW_LOCK` 位区分 Locked 和 Follow |

**A8 查询。** 常规查询间隔为 4 s，等待模式命令回执时暂停。每次 `requestGimbalMode(requestId)` 使用独立 UDP 本地端口，只接收 1500 ms 内来自配置 IP 和端口的有效 `0x0A` 应答，按 `requestId` 匹配查询。A8 的 MAVLink 姿态标志只用于检查反馈冲突。

**状态复用。** `SiyiSdk` 将模式应答中的 `recordingStatus` 交给[相机在线检测](#a8-connection)，同时刷新录像与 SD 状态。如果查询发出后已收到普通套接字的相机状态，或已发送录像切换命令，本次模式回包只用于更新运动模式。

**其他云台。** 模式未知或等待反馈时，控制器每隔至少 2 s 通过 `COMMAND_LONG`（ID 76）发送 `MAV_CMD_REQUEST_MESSAGE`（命令编号 512），`param1=285`。集成云台向管理组件请求，独立云台向设备组件请求。前后两条消息的 `time_boot_ms` 均非零时，丢弃时间戳重复或倒退不超过 1 s 的样本。

<a id="gimbal-mode"></a>

#### 3.6.5 Lock／Follow 的命令与回读

顶部按钮保存目标模式和点击时的 `sessionRevision`。`requestYawLock()` 检查版本、控制权、A8 查询条件以及管理组件是否已有命令 1000 在等待。通过后将 pitchRate、yawRate 清零，调用 `sendRate()` 发送模式请求并停止原有的周期速率命令。

<a href="docs/assets/custom-development/diagrams/14-gimbal-mode-feedback.svg"><img src="docs/assets/custom-development/diagrams/14-gimbal-mode-feedback.svg" alt="A8 云台偏航锁定与跟随控制" width="50%" /></a>

| 阶段 | 成功条件与时限 |
|---|---|
| `AwaitingAck` | 最多等 5 s。`MAV_RESULT_IN_PROGRESS` 继续等待。管理组件接受命令且仍持权时，A8 另发 SIYI `0x0C`，功能码 `03` 为 Lock、`04` 为 Follow |
| `AwaitingFeedback` | 进入本阶段后限时 5 s。经过 400 ms 稳定期后，A8 立即查询 `0x0A`，等待期间每 2 s 重查。新样本与目标模式一致且 QGC 仍持权时确认成功 |
| `Idle` | 清除等待标志。拒绝、发送失败、失权、超时、切换目标或被其他操作取消时，`commandFailed` 通知界面 |

原生 `yawLock` 在等待期间可暂存目标，顶部标签显示已确认的模式。姿态角与世界方位角的换算见 [3.8 双罗盘](#compass)。

<a id="gimbal-source-files"></a>

#### 3.6.6 源码定位

| 功能定位 | 源码入口 |
|---|---|
| 顶部控件与控制权动作 | [GimbalIndicator.qml](custom/src/UI/toolbar/GimbalIndicator.qml) |
| 接管、预激活及最终姿态 ACK | [GimbalCenterCoordinator.cc](custom/src/Gimbal/GimbalCenterCoordinator.cc)、[GimbalCenterCoordinator.h](custom/src/Gimbal/GimbalCenterCoordinator.h) |
| 模式来源与命令确认 | [GimbalModeController.cc](custom/src/Gimbal/GimbalModeController.cc) |
| A8 模式命令与专用查询 | [GimbalControlManager.cc](custom/src/Gimbal/GimbalControlManager.cc)、[SiyiSdk.cc](custom/src/Gimbal/SiyiSdk.cc)、[SiyiProtocol.cc](custom/src/Gimbal/SiyiProtocol.cc) |
| 原生命令参数和控制权 | [GimbalController.cc](src/Gimbal/GimbalController.cc)、[Gimbal.h](src/Gimbal/Gimbal.h)、[Vehicle.cc](src/Vehicle/Vehicle.cc) |
| 对象创建和事务互联 | [CustomPlugin.cc](custom/src/CustomPlugin.cc) |

---

<a id="unirc"></a>

### 3.7 UniRC SDK 遥控通道与图传遥测

<a id="unirc-interfaces"></a>

#### 3.7.1 接口、配置与数据分发

在 Android 的“应用设置 → 飞行视图 → UniRC SDK”选择接口并查看 CH1～CH16。`UniRcChannelController` 在应用处于前台、SDK 已启用且接口有效时连接遥控器。通道上报与图传查询共用连接，各自计时。

| 设置键 | 默认值 | 作用 |
|---|---|---|
| `uniRcChannelControlEnabled` | `true` | 启用通道订阅和图传查询。关闭时取消输入并释放连接 |
| `uniRcSdkInterface` | `1` | `1` 选 UART2，`0` 选 Bluetooth。更改接口后重新连接 |
| `uniRcSdkBluetoothAddress` | `41:42:9E:3D:A5:D2` | 蓝牙目标 MAC，仅在选择 Bluetooth 时显示。修改地址会重建连接 |
| `uniRcZoomDirectionReversed` | `false` | 位于“SIYI A8 Mini Gimbal Camera”设置组，切换 CH9 方向后重新等待 CH9 回中、CH10 松开 |

- **UART2** 使用 `/dev/ttyHS2`，115200 bit/s、8 数据位、无校验、1 停止位、无流控。`UniRcSerialPort` 通过 `termios` 和 `QSocketNotifier` 非阻塞收发，短写或 `EAGAIN` 时缓存余下字节，写缓存上限为 64 KiB。
- **Bluetooth** 使用经典蓝牙 RFCOMM。Android 授予附近设备权限、开启蓝牙并完成系统配对后，`QBluetoothSocket::connectToService()` 连接目标 MAC 的 SerialPort 服务。

<a href="docs/assets/custom-development/diagrams/15-unirc-dispatch.svg"><img src="docs/assets/custom-development/diagrams/15-unirc-dispatch.svg" alt="UniRC 遥控通道与图传遥测分发" width="50%" /></a>

<a id="unirc-protocol"></a>

#### 3.7.2 SDK 帧格式与连接时序

多字节整数均用小端序。`StreamParser` 保留未收全的帧，连续提取完整帧。遇到错误长度或校验失败时，重新搜索 `55 66` 帧头。

| 字节偏移 | 字段 | 编码与取值 |
|---|---|---|
| 0～1 | 帧头 | 固定 `55 66` |
| 2 | `control` | 请求 `1`，周期通道上报 `0`，图传应答 `2` |
| 3～4 | `length` | 载荷字节数，最大 512。整帧长 `length + 10` 字节 |
| 5～6 | `sequence` | 16 位序号，当前请求默认传 0，接收时不核对回显 |
| 7 | `command` | UniRC SDK 命令码，`0x42` 为通道数据，`0x44` 为图传信息 |
| 8 起 | `payload` | `0x42` 请求含 1 字节频率码，上报含 16 个 `int16`，共 32 字节。`0x44` 请求为空，应答为 8 字节 |
| 末尾 2 字节 | `CRC16` | CRC16/XMODEM，从帧头算到载荷末尾，初值 `0`，多项式 `0x1021` |

**订阅与关闭**

连接成功后，`_startChannelStream()` 连发 3 份 `0x42` 开启请求，频率码为 `5`（20 Hz）。禁用、切换接口、进入后台或退出时，控制器先取消输入、停止图传查询、清空解析器和图传状态。传输仍连通且本次会话收到过通道帧时，再尝试连发 3 份频率码为 `0` 的关闭请求。传输故障时直接断开。

| 阶段 | 时限或间隔 | 触发与处理 |
|---|---|---|
| 蓝牙权限或电源检查 | 3 s | `_reconcile()` 检查未通过且没有待处理的权限申请时，安排复查 |
| RFCOMM 连接 | 10 s | 超时进入故障重连流程 |
| `0x42` 本地写出 | 最长 10 s | 等待请求队列排空，`_markChannelRequestTransmitted()` 记录写出完成 |
| 等待首个通道帧 | 写出后 1.5 s | 收到 `control=0`、`command=0x42`、`length=32` 且校验通过的帧后，`sdkRouteActive` 置为 `true` |
| 后续通道上报 | 350 ms | 每个格式正确的通道帧重新计时，数值相同也有效。到期先读缓冲区，仍无新帧才判定中断 |
| 图传查询 | 启动时尝试一次，之后每 1 s | `0x42` 已写出且发送队列空闲时发送 1 份 `0x44`，可早于首个通道帧 |
| 图传有效期 | 3 s | 合法 `0x44` 应答仅刷新图传计时。通道中断导致连接关闭时，图传状态立即失效 |
| A8 变倍启动重试 | 至少 250 ms | 首次启动未成功且持续收到同方向输入时再试 |
| 蓝牙断开 | 1 s | 到期仍未断开时调用 `abort()` |
| 故障重连 | 10 s | `_scheduleTransportFailure()` 关闭旧连接，满足运行条件时再次连接 |

<a id="channel-table"></a>

#### 3.7.3 CH1～CH16 输入范围、方向与输出

`_handleChannelPacket()` 先更新 `channelValues` 并发出 `rawChannelsReceived`，再依次处理 Rouke 和 A8。表中数值为 SDK 原始 PWM，数组从 0 开始。应用在前台、4G 路由就绪、16 路均在 `[900,2100]` 且样本未满 350 ms 时，`RC_CHANNELS_OVERRIDE`（ID 70）按[通信页设定的帧率](#cellular-override)转发全部 16 路原值。CH7～CH14 同时用于 QGC 的相机和云台控制。

| 通道／下标 | 用途 | 输入区间与方向 | 输出与触发条件 |
|---|---|---|---|
| CH1／0 | 4G 飞控输入 | `[900,2100]`，无本地动作阈值，方向由飞控映射决定 | `chan1_raw` 原值转发 |
| CH2／1 | 4G 飞控输入 | `[900,2100]`，无本地动作阈值，方向由飞控映射决定 | `chan2_raw` 原值转发 |
| CH3／2 | 4G 飞控输入 | `[900,2100]`，无本地动作阈值，方向由飞控映射决定 | `chan3_raw` 原值转发 |
| CH4／3 | 4G 飞控输入 | `[900,2100]`，无本地动作阈值，方向由飞控映射决定 | `chan4_raw` 原值转发 |
| CH5／4 | 4G 飞控输入 | `[900,2100]`，无本地动作阈值，方向由飞控映射决定 | `chan5_raw` 原值转发 |
| CH6／5 | 4G 飞控输入 | `[900,2100]`，无本地动作阈值，方向由飞控映射决定 | `chan6_raw` 原值转发 |
| CH7／6 | A8 偏航检测 | `[900,1399]`、`[1601,2100]` 均为手动偏转，`[1400,1600]` 为中位 | 两侧均将 CH10 下一动作置为回中，QGC 不据此计算偏航速度 |
| CH8／7 | A8 俯仰检测 | `[900,1399]`、`[1601,2100]` 均为手动俯仰，`[1400,1600]` 为中位 | 两侧均将 CH10 下一动作置为回中，QGC 不据此计算俯仰速度 |
| CH9／8 | A8 变倍 | `[900,1474]` 缩小（−1），`[1475,1525]` 停止（0），`[1526,2100]` 放大（+1） | 先回中位再启动。CH10 触发 1.0× 时若拨轮仍偏转，回到中位后重新解锁。`uniRcZoomDirectionReversed=true` 交换放大和缩小方向 |
| CH10／9 | A8 回中／俯视与 1.0× 变倍 | `[900,1250]` 松开，`[1251,1749]` 保持原状态，`[1750,2100]` 按下 | 松开后按下，MAVLink 交替请求俯仰 0°、−90°，机体相对偏航均为 0°。每次新动作同时通过 SIYI `0x0F` 将镜头设为 1.0× |
| CH11／10 | Rouke 偏航速度 | `[900,1399]` 负，`[1400,1600]` 为 0，`[1601,2100]` 正。行程限制在 1050～1950 | `yaw_speed`，`roukeYawSpeedLimit` 默认 350（10 档），`roukeYawReversed=true` 反向 |
| CH12／11 | Rouke 俯仰速度 | `[900,1399]` 负，`[1400,1600]` 为 0，`[1601,2100]` 正。行程限制在 1050～1950 | `pitch_speed`，`roukePitchSpeedLimit` 默认 105（3 档），`roukePitchReversed=true` 反向 |
| CH13／12 | Rouke 横滚速度 | `[900,1399]` 正，`[1400,1600]` 为 0，`[1601,2100]` 负。行程限制在 1050～1950 | `roll_speed`，`roukeRollSpeedLimit` 默认 350（10 档），代码固定反向 |
| CH14／13 | Rouke 回中 | `[900,1250]` 松开，`[1251,1749]` 保持原状态，`[1750,2100]` 按下 | 先松开，按下沿停止速度输出并请求一次 `gimbal_center`。回中结束后三轴需同时回中位 |
| CH15／14 | 4G 飞控输入，双挡按钮 | `[900,2100]`，实机按键在 `1200` 和 `1700` 之间切换 | QGC 将原始 PWM 写入 `chan15_raw`，飞控按 CH15 的通道映射执行对应功能 |
| CH16／15 | 4G 飞控输入 | `[900,2100]`，无本地动作阈值，方向由飞控映射决定 | `chan16_raw` 原值转发 |

**各组输入的有效条件**

- [A8 通道](#a8-rc-channels)要求 CH9、CH10 均有效。任一路越界即复位变倍和按钮状态。CH7、CH8 分别忽略越界值，任一有效手动输入都先于同帧 CH10 按下沿处理。[云台姿态控制](#gimbal)负责确认动作并更新下一动作。
- [Rouke 通道](#rouke-rc-channels)要求 CH11～CH13 都有效，首次操作前三轴需同时回到中位。三轴以 1500 为中心，超出 1050～1950 的有效值按满行程计算。CH14 越界仅复位回中按钮。详见[速度换算](#rouke-speed-mapping)与[停轴、回中](#rouke-gimbal-transactions)。
- [4G 转发](#cellular-override)在任一路越界或输入超时后停止。此前正在转发且链路可写时，QGC 发送一帧通道释放报文，恢复后等待新的有效样本。

<a id="unirc-video-link"></a>

#### 3.7.4 图传应答与连接状态

**`0x44` 的 8 字节应答载荷**

| 偏移 | 字段与编码 | 换算或有效范围 | 使用位置 |
|---|---|---|---|
| 0～1 | `video_up`，`uint16` | 原值 ÷ 10，Kbps | 解析为 `videoUpKbps` |
| 2～3 | `video_down`，`uint16` | 原值 ÷ 10，Mbps | 解析为 `videoDownMbps` |
| 4 | `channel`，`uint8` | 1～16 | 校验无线信道 |
| 5～6 | `signal_strength`，`int16` | 0～100% | 展开图传详情页查看信号强度百分比 |
| 7 | `signal_quality`，按 `int8` 补码解析 | −15～30 | 顶栏实时数值、信号格、质量分档及 [Local 弱信号提示](#link-quality-prompt) |

信道、强度或质量任一越界时丢弃整份应答。`UniRcLinkStatus` 以最近一份有效应答为准，重复值也会刷新 3 s 有效期。活动车辆通信正常时，[顶栏图传入口](custom/src/UI/toolbar/UniRcLinkIndicator.qml) 显示质量原值并保留负号。点击后，[详情页](custom/src/QmlControls/UniRcLinkIndicatorPage.qml) 同时显示强度百分比、质量等级和质量原值。

| 质量值 | 顶栏显示 | 质量等级 |
|---|---|---|
| −15～4 | 红色 1 格，显示当前值 | 弱 |
| 5～9 | 橙色 3 格，显示当前值 | 中 |
| 10～30 | 绿色 5 格，显示当前值 | 强 |
| 未收到有效应答或样本满 3 s | 灰色空格，显示 `--` | 未获取 |

| 状态属性 | 判断依据 |
|---|---|
| `bluetoothConnected`、`uartConnected`、`transportConnected` | 分别表示蓝牙已连接、串口已打开、任一传输已建立 |
| `sdkRouteActive`、`channelValues` | 当前连接已收到格式正确的 `0x42` 上报时显示最近 16 路原值，否则设置页显示 `--` |
| `channelInputActive` | A8 的 CH9、CH10 通过范围检查，按钮和变倍是否解锁另行判断 |
| `UniRcLinkStatus::available` | 当前连接在最近 3 s 内收到有效 `0x44` 应答 |
| `UniRcLinkStatus::hasFreshSample()` | 当前样本有效且 3 s 到期定时器仍有剩余时间。链路控制器用此条件区分设备上报的 质量值 0 和状态失效后的清零值 |
| `diagnosticStage`、`diagnosticSummary`、`lastError` | 连接阶段、收发与队列统计、最近错误 |

<a id="unirc-source-files"></a>

#### 3.7.5 源码入口

| 文件 | 关键方法与职责 |
|---|---|
| [UniRcChannelController.cc](custom/src/Android/UniRcChannelController.cc) | `_reconcile()`、`_handleChannelPacket()`、输入 watchdog、0x44 查询及三组通道路由 |
| [UniRcProtocol.cc](custom/src/Android/UniRcProtocol.cc) | CRC、SDK 帧构造、流式拆帧、16 通道与图传字段解析 |
| [UniRcSerialPort.cc](custom/src/Android/UniRcSerialPort.cc) | UART2 termios、非阻塞 I/O、短写缓存和句柄释放 |
| [UniRcChannelPolicy.h](custom/src/Android/UniRcChannelPolicy.h)、[实现](custom/src/Android/UniRcChannelPolicy.cc) | CH7/8 手动检测、CH9 中位/方向、CH10 双阈值边沿 |
| [RoukeGimbalController.cc](custom/src/Gimbal/RoukeGimbalController.cc)、[RoukeGimbalSpeed.h](custom/src/Gimbal/RoukeGimbalSpeed.h) | CH11～14、方向、档位、50 ms 刷新、350 ms 超时、回中仲裁 |
| [GimbalCenterCoordinator.cc](custom/src/Gimbal/GimbalCenterCoordinator.cc)、[Ch10GimbalActionState.h](custom/src/Gimbal/Ch10GimbalActionState.h) | CH10 与 UI 共享姿态动作及下一动作状态 |
| [UniRcOverrideController.cc](custom/src/Comms/UniRcOverrideController.cc)、[UniRcOverridePolicy.h](custom/src/Comms/UniRcOverridePolicy.h) | 4G 整帧校验、16 路原值转发与通道释放 |
| [UniRcLinkStatus.cc](custom/src/Android/UniRcLinkStatus.cc) | 图传质量分档和独立有效期 |
| [GimbalControl.SettingsGroup.json](custom/src/Gimbal/GimbalControl.SettingsGroup.json)、[GimbalControlSettingsGroup.qml](custom/src/UI/AppSettings/GimbalControlSettingsGroup.qml) | 接口、MAC、方向、三轴速度默认值和通道显示 |
| [UniRcLinkIndicatorPage.qml](custom/src/QmlControls/UniRcLinkIndicatorPage.qml)、[UniRcLinkIndicator.qml](custom/src/UI/toolbar/UniRcLinkIndicator.qml)、[UniRcSignalIcon.qml](custom/src/QmlControls/UniRcSignalIcon.qml) | 图传详情、信号格数与颜色 |

---

<a id="compass"></a>

### 3.8 飞行器航向与云台世界方位角双罗盘

<a id="compass-display"></a>

#### 3.8.1 显示入口与数据来源

“应用设置 → 飞行视图 → Instrument Panel”提供两个独立的布尔开关，默认均为 `false`，修改后即时生效。任一视频进入全屏时，`FlyViewCustomLayer` 隐藏两条罗盘。

| 位置与设置键 | 角度来源 | 开启后的显示条件 |
|---|---|---|
| 底部机头航向 `FlyView/showHeadingCompassBar` | `activeVehicle.heading.rawValue` | 存在活动飞行器且航向为有限数。底部不另设样本超时 |
| 顶部云台方位 `FlyView/showGimbalHeadingCompassBar` | `gimbalAzimuthProvider.absoluteYaw` | A8 视频 1 占据主画面，三维视图关闭，活动云台存在，飞行器通信正常，方位有效且顶部有可用宽度 |

顶部显示活动 MAVLink 云台相对于地理北向的方位。切换相机控制栏不会改变主画面判定。底部使用原生航向，常规姿态处理会截去角度的小数部分。顶部直接从报文计算，保留小数参与参考系转换。

<a id="compass-samples"></a>

#### 3.8.2 MAVLink 数据、设备匹配与时效

`CustomPlugin::mavlinkMessage()` 将消息交给 `GimbalAzimuthProvider`。消息的 SYSID 必须与飞行器一致，飞控航向还要求来源 COMPID 等于 `vehicle->compId()`。

| MAVLink 消息 | 顶部罗盘使用的字段 | 换算及优先级 |
|---|---|---|
| `GIMBAL_DEVICE_ATTITUDE_STATUS`（ID 285） | `q=[w,x,y,z]`、`flags`、`delta_yaw`、`delta_yaw_velocity`、`gimbal_device_id`、`time_boot_ms` | 提取云台姿态、设备标识及参考系。`gimbal_device_id` 仅接受 0～6 |
| `ATTITUDE`（ID 30） | `yaw`、`time_boot_ms` | 弧度乘 `180/π` 得到机体航向 |
| `ATTITUDE_QUATERNION`（ID 31） | `q1～q4`、`time_boot_ms` | 使用原始四元数求航向，忽略显示旋转 `repr_offset_q`。两种姿态源取设备时间较新的样本，同一时刻优先四元数 |
| `HIGH_LATENCY`（ID 234） | `heading`，`[0,36000]` | 原值 ÷ 100 得到度数。原生 `Vehicle::_handleHighLatency()` 写入底部航向时使用原值 × 2，两处换算不同 |
| `HIGH_LATENCY2`（ID 235） | `heading`，`[0,180]` | 原值 × 2 得到度数。两种高延迟消息共用一个后备值，常规姿态源均无有效样本时才使用 |

**设备匹配**

按飞行器、来源组件和上报设备号缓存云台姿态。活动设备号为 1～6 时，优先查找 `(managerCompid, deviceId)`。没有对应记录时才查找独立云台的 `(deviceId, 0)`。已匹配的记录过期后，顶部隐藏，不切换到其他组件的较新数据。

**时间与失效条件**

- 云台姿态和各航向源分别按本地单调时钟计时，接收后 `≤2000 ms` 有效。新数据到达时重新计算，每 250 ms 复查当前设备。飞行器失联时清空该机缓存。
- 同一来源的 `time_boot_ms` 重复或回退不超过 1000 ms 时，忽略该帧。更大的回退按发送端重启处理，正常的 32 位回绕仍算前进。云台相邻两帧有任一时间戳为 0 时跳过重复、乱序检查，兼容持续上报 0 的设备。

<a href="docs/assets/custom-development/diagrams/16-dual-compass.svg"><img src="docs/assets/custom-development/diagrams/16-dual-compass.svg" alt="云台绝对方位与飞控航向显示" width="50%" /></a>

<a id="compass-reference"></a>

#### 3.8.3 参考系转换与角度示例

`GimbalAzimuthPolicy::calculate()` 先归一化云台四元数 `q`。`qz(θ)` 表示绕 Z 轴旋转 θ 弧度，`yaw()` 提取角度，`wrap180()` 将结果限制在 `[-180°,180°)`。下表的 `heading` 以度为单位。

| 姿态标志与参考条件 | 世界方位角 | `referenceSource` |
|---|---|---|
| 仅置位 `YAW_IN_EARTH_FRAME` | `wrap180(yaw(q))` | `ReportedEarthFrame` |
| 仅置位 `YAW_IN_VEHICLE_FRAME`，`delta_yaw` 可用 | `wrap180(yaw(qz(delta_yaw) × q))` | `DeltaYaw`，同时置 `usingDeltaYaw=true` |
| 仅置位 `YAW_IN_VEHICLE_FRAME`，偏移不可用，飞控航向有效 | `wrap180(yaw(qz(heading × π/180) × q))` | `VehicleHeadingFallback` |
| 两种标志均未置位，飞控航向有效 | 当前倒装 A8 按机体相对角计算，通常可写为 `wrap180(heading + feedbackYaw)` | `ConfiguredLegacyVehicleHeading` |
| 两种标志同时置位、四元数无效或缺少所需参考 | `valid=false`，`absoluteYaw=NaN` | `Invalid` |

`delta_yaw` 以弧度表示。控制器在同一设备的连续有效样本内记录扩展字段支持情况。首次确认要求明确指定一种参考系，且报文中完整的 `delta_yaw` 或 `delta_yaw_velocity` 至少一项为非零有限值、负零或 NaN。仅有正零填充不能确认支持。确认后，当前 `delta_yaw` 为有限数即可使用，包括 0。

A8 未指定参考系时采用 `legacyYawReference=VehicleHeading`、`legacyYawReversed=false`，忽略 `delta_yaw`。右转为正、左转为负，Lock 与 Follow 都按此约定换算。

| 示例状态 | 飞控 heading | 相对 feedbackYaw | 世界方位角 |
|---|---:|---:|---:|
| 初始朝向 | 100° | +20° | 120° |
| Lock 保持光轴方向，机体右转 | 130° | −10° | 120° |
| 之后遥控云台再右转 15° | 130° | +5° | 135° |

<a id="compass-scale"></a>

#### 3.8.4 刻度绘制与布局

`FlyViewCompassBar` 把角度归一化到 `[0°,360°)`，正北、正东、正南、正西依次为 0°、90°、180°、270°。中央指针固定，读数四舍五入后对 360 取余。顶部通过 `Qt.binding()` 绑定 `absoluteYaw`，读数带“Gimbal”前缀。

`Repeater` 生成 11 个间隔 45° 的方位标签。以下公式用未折回的标签角定位，使航向从 358° 变为 2° 时刻度连续跨过正北。

```text
标签角 = floor(当前航向 / 45) × 45 + (索引 − 5) × 45，索引为 0～10
标签 x = 条宽 / 2 + (标签角 − 当前航向) × 条宽 / 360 − 标签宽 / 2
```

两条罗盘的首选宽度均为 50 个默认字符宽度。顶部避开左右工具和右侧相机栏，尽量居中。底部按整页宽度扣除两侧边距后居中。`QGCToolInsets` 只为可见的罗盘预留空间。

<a id="compass-source-files"></a>

#### 3.8.5 代码入口

| 功能 | 源码定位 | 关键方法／属性 |
|---|---|---|
| 设置 | [FlyViewCustom.SettingsGroup.json](custom/src/Settings/FlyViewCustom.SettingsGroup.json)、[FlyViewSettings.qml](custom/src/UI/AppSettings/FlyViewSettings.qml) | 两个罗盘开关及默认值 |
| 底部航向 | [VehicleFactGroup.cc](src/Vehicle/FactGroups/VehicleFactGroup.cc)、[Vehicle.cc](src/Vehicle/Vehicle.cc) | `_handleAttitudeWorker()`、`_handleHighLatency()`、`_handleHighLatency2()` |
| 顶部消息入口 | [CustomPlugin.cc](custom/src/CustomPlugin.cc) | `mavlinkMessage()` |
| 设备、样本及过期 | [GimbalAzimuthProvider.cc](custom/src/Gimbal/GimbalAzimuthProvider.cc) | `handleMavlinkMessage()`、`_publishActiveSample()`、`_publishResult()` |
| 航向样本选择 | [GimbalHeadingTelemetry.cc](custom/src/Gimbal/GimbalHeadingTelemetry.cc) | `update()`、`heading()`、2000 ms 时效 |
| 姿态数学 | [GimbalAzimuthPolicy.cc](custom/src/Gimbal/GimbalAzimuthPolicy.cc) | `calculate()`、四元数乘法、`wrap180()` |
| 显隐与几何 | [FlyViewCustomLayer.qml](custom/src/FlightDisplay/FlyViewCustomLayer.qml)、[FlyView.qml](custom/src/FlightDisplay/FlyView.qml) | `a8VideoIsMain`、Loader、inset |
| 刻度与文本 | [FlyViewCompassBar.qml](custom/src/FlightDisplay/FlyViewCompassBar.qml) | `_normalize()`、`_directionLabel()`、`_indicatorText()` |

---

<a id="power"></a>

### 3.9 电源系统、燃料电池与燃料遥测

<a id="power-indicators"></a>

#### 3.9.1 界面入口与数据来源

`CustomFirmwarePlugin::toolIndicators()` 用 `PowerSystemIndicator` 替换原生电池入口，在其后插入 `FuelStatusIndicator`。点击电源图标打开 `PowerSystemIndicatorPage`，左栏显示电池测量值、低压参数和锂电池 SOC，右栏显示燃料电池控制器（FCS）的状态、控制按钮和机载电脑测量值。点击 Fuel 图标查看燃料余量。

| 位置 | MAVLink 消息 | 数据对象与用途 |
|---|---|---|
| 电源图标和详情左栏 | `BATTERY_STATUS`（ID 147） | `Vehicle.batteries.get(0)`，电池电压、功率和低压档位 |
| 电源详情及图标右上角 | `FUEL_CELL_CONTROL`（ID 61000）和 `FUEL_CELL_STATUS`（ID 61001） | `FuelCellControllerManager`，控制请求、设备阶段、SOC、DCDC 输出电流和状态圆点 |
| 电源详情右栏 | `FUEL_CELL_TELEMETRY`（ID 61002） | `FuelCellTelemetry`，机载电脑提供的温度、压力、电堆测量和状态码 |
| Fuel 图标和详情 | `FUEL_STATUS`（ID 371） | `Vehicle.fuelStatus`，剩余百分比、数量、流量和温度 |
| 飞行页母线告警条 | `GENERATOR_STATUS`（ID 373） | `Vehicle.generator.busVoltage`，母线持续低压提示 |
| 状态消息和告警弹窗 | `FUEL_CELL_MONITOR_STATUS`（ID 61003）和 `EVENT`（ID 410） | `FuelCellMonitorManager`，当前异常、状态变化和监测中断提示 |

<a href="docs/assets/custom-development/diagrams/17-power-telemetry.svg"><img src="docs/assets/custom-development/diagrams/17-power-telemetry.svg" alt="电源与燃料遥测功能框图" width="50%" /></a>

<a id="power-battery"></a>

#### 3.9.2 电池测量、低压档位与参数编辑

有活动飞行器时显示电源入口，离线编辑时隐藏。电池列表按设备 ID 升序排列，页面取第一块电池。`VehicleBatteryFactGroup` 的界面通知周期为 1000 ms。通信中断、缺少电池或所需数值无效时，测量项显示长横线和对应单位，如 `— V`、`— W`。

| 测量项 | 来源与换算 | 显示格式 |
|---|---|---|
| 电压 | 累加 `voltages` 的前 10 项和 `voltages_ext` 的前 4 项，分别遇到 65535 和 0 时结束对应数组的累加。每项除以 1000，将 mV 转为 V | 2 位小数，V |
| 电流 | `current_battery / 100`，原值 −1 表示未知 | 2 位小数，A |
| 功率 | `voltage × current`，两项都须有效 | 取整，W |
| 已消耗能量 | `energy_consumed` 为负时未知。详情将 `energyConsumed` 的数值（hJ）除以 36，换算成 Wh | 2 位小数，Wh |

**总电压分级**

`batteryState()` 在通信中断或没有电池时返回 `UNDEFINED`。有电池时优先保留飞控上报的 `FAILED`、`UNHEALTHY` 和 `CHARGING`。其余状态在总电压有效且 `LOW > CRITI > EMERG > 0` 时按电压即时分级，条件不足时沿用 `chargeState`。

| 总电压 V 或优先状态 | 显示档位 | 图标颜色 |
|---|---|---|
| `V < EMERG` | EMERGENCY | 红 |
| `EMERG ≤ V < CRITI` | CRITICAL | 橙 |
| `CRITI ≤ V < LOW` | LOW | 黄 |
| `V ≥ LOW` | OK | 绿 |
| `FAILED`、`UNHEALTHY` | 保留原状态 | 红 |
| `CHARGING`、`UNDEFINED` 等其余显示状态 | 保留对应状态 | 主题文字色 |

**飞控参数与编辑条件**

| 参数 | 元数据默认值 | 用途 |
|---|---:|---|
| `UAVCAN_POW_LOW` | 47.4 V | 正常与低压分界 |
| `UAVCAN_POW_CRITI` | 45.6 V | 低压与严重低压分界 |
| `UAVCAN_POW_EMERG` | 44.4 V | 严重低压与紧急低压分界 |
| `COM_LOW_BAT_ACT` | 读取飞控参数 | 按原生枚举选择低电量处置动作 |

`CustomFirmwarePlugin::_getMetaDataForFact()` 为三个电压参数设置 2 位小数、0.1 V 步进及飞控重启标记。分级使用飞控实际参数值。`FactPanelController` 在参数就绪后读取四个 Fact，全部存在才显示配置组。通信正常时可编辑，`ParameterManager` 将修改写入飞控。切换飞行器时关闭旧详情并重建参数控制器。

<a id="power-fuel"></a>

#### 3.9.3 Fuel 余量与发电机母线告警

**燃料字段和显示单位**

`VehicleFuelStatusFactGroup` 按 1000 ms 周期通知界面。收到 `FUEL_STATUS`（ID 371）后，`telemetryAvailable` 使 Fuel 入口可见。各设备的消息写入同一组 Fact，`fuelId` 标识最近上报的设备。

| 消息字段 → Fact | 显示位置与精度 |
|---|---|
| `id → fuelId`、`fuel_type → fuelType` | 设备编号与类型。类型 1 时数量后缀为 ml，类型 2 为 MPa，其余类型无后缀。界面直接使用原值 |
| `percent_remaining → percentRemaining` | 顶部和详情显示整数百分比。协议范围 0～100%，255 表示未知 |
| `remaining_fuel → remainingFuel` | 有限值显示在顶部第二行，详情保留 1 位小数 |
| `maximum_fuel → maximumFuel` | 详情显示容量，1 位小数 |
| `consumed_fuel → consumedFuel` | 详情显示消耗量，1 位小数 |
| `flow_rate → flowRate` | 详情保留 2 位小数，无单位后缀 |
| `temperature → temperature` | 详情保留 1 位小数，K |

顶部图标和百分比在 `p > 50%` 时为绿色，`25% < p ≤ 50%` 时为橙色，`p ≤ 25%` 时为红色。QML 收到 NaN 时用主题文字色显示 `n/a`，详情隐藏其他值为 NaN 的测量行。解码器对百分比 255 调用 `setRawValue(qQNaN())`，但 `percentRemaining` 是 `uint8` 类型，写入时经过 `toUInt()` 转换，无法保留 NaN。

**母线低压确认与解除**

飞行器参数就绪后，`GeneratorBusVoltageAlert` 读取 `GENERATOR_STATUS`（ID 373）的 `bus_voltage`。`VehicleGeneratorFactGroup` 的界面通知周期为 1000 ms。电压阈值 `COM_GEN_V_LOW`（V）和确认时间 `COM_GEN_LOW_T`（s）均取自飞控。

| 条件 | 计时与状态 |
|---|---|
| 正常且 `V < COM_GEN_V_LOW` | 连续达到确认时间后进入低压告警 |
| 告警且 `V > COM_GEN_V_LOW` | 连续达到确认时间后解除告警 |
| 电压等于阈值或返回原区间 | 取消待确认计时，保留已确认状态 |
| 确认时间为 0 | 满足条件即切换状态 |
| 阈值或确认时间变化 | 取消原计时，按新参数重新判断 |
| 电压或参数非有限、确认时间为负、车辆失联 | 停止计时并隐藏提示。条件恢复后从保留的状态继续判断 |
| 切换飞行器 | 清除已确认状态和计时，重新绑定参数 |

`_updateWarningState()` 在条件首次成立时启动一次性定时器，后续同方向样本沿用原起点。`_completePendingTransition()` 到期复核最近的电压值。模块没有独立的电压样本超时。`_warningActive && _telemetryValid` 时显示告警，电压保留 1 位小数。

<a id="fcs-commands"></a>

#### 3.9.4 FCS 控制请求、状态与反馈

`corePlugin.fuelCellController` 绑定活动飞行器，沿已连接、非回放的 MAVLink 2 主链路发送 `FUEL_CELL_CONTROL`（ID 61000）。飞控通过 `FUEL_CELL_STATUS`（ID 61001）返回请求结果和设备状态。例如启动请求获接受时，界面显示 `Accepted`。设备进入启动阶段、完成启动、开始运行分别由 `device_state` 的 4、5、6 表示。

<a href="docs/assets/custom-development/diagrams/18-fuel-cell-control.svg"><img src="docs/assets/custom-development/diagrams/18-fuel-cell-control.svg" alt="燃料电池控制请求与状态回传" width="50%" /></a>

**状态字段与有效期**

来源 SYSID 和 COMPID 必须与活动飞行器及其飞控组件一致。`connection_state`、`control_command` 或 `device_state` 超出下表范围时丢弃整帧。通信正常且距最近一次有效状态不足 1000 ms 时，`telemetryFresh=true`。在此基础上，`connection_state=1` 才有 `deviceDataValid=true`。

| 状态字段 | 编码和显示规则 |
|---|---|
| `connection_state` | 0 从未连接，1 已连接，2 曾连接后断开。QGC 内部 `Unknown=-1`，页面区分尚未收到状态与遥测过期 |
| `control_command` | 0 停机，1 开机，2 紧急停机。状态有效时显示飞控当前保持的命令 |
| `requested_power` | `uint16`，0～65535 W，整数。状态有效时显示 |
| `soc` | `uint16`，原值 ÷ 100，编码对应 0～655.35%，保留 2 位小数。设备连接有效时显示在锂电池栏，界面不限制到 100% |
| `dcdc_output_current` | `uint16`，原值 ÷ 100，0～655.35 A，保留 2 位小数。设备连接有效时显示，65535 也有效 |
| `device_state` | 接受 0～15，设备连接有效时显示。14、15 显示未知状态和原始编号 |
| `response_request_id`、`control_result` | 前者与当前 `request_id` 匹配时，后者决定该次请求结果。其他请求的状态帧仍更新测量值 |

**设备状态码与电源图标圆点**

| 值 | 状态 | 值 | 状态 |
|---:|---|---:|---|
| 0 | 上电中 | 7 | 停机中 |
| 1 | 上电完成 | 8 | 停机完成 |
| 2 | 进入待机 | 9 | 进入故障停机 |
| 3 | 待机 | 10 | 故障停机完成 |
| 4 | 启动中 | 11 | 进入紧急停机 |
| 5 | 启动完成 | 12 | 紧急停机完成 |
| 6 | 运行中 | 13 | 输出电流受限 |

状态有效且 `connection_state=2` 时，图标右上角显示红点。连接正常时，设备状态 9～12 显示红点，13 显示橙点。其他状态或遥测过期时隐藏圆点。图标本身的颜色仍由电池档位决定。

**控制操作与命令字段**

所有操作要求设备连接有效、主链路可发送 MAVLink 2 且 `sessionRevision` 与当前会话一致。开机、停机、故障复位还要求没有待确认请求，且已结束复位冷却。确认框打开时记录会话版本，切换飞行器或失联时关闭。

| 操作与方法 | `control_command` | `reset_fault` | 交互 |
|---|---:|---:|---|
| 开机 `requestStartFcs()` | 1 | 0 | 直接提交 |
| 停机 `requestStopFcs()` | 0 | 0 | 确认后提交 |
| 紧急停机 `requestEmergencyStopFcs()` | 2 | 0 | 确认后用新请求号替换普通待确认请求。冷却期内可提交，紧停已在等待确认时禁止重复提交 |
| 故障复位 `requestFaultReset()` | 0 | 1 | 确认后将命令切到停机并请求复位。飞控接受后开始 400 ms 本地冷却，故障是否消除由设备状态判断 |

**请求编号与重发**

`request_id` 为 `uint32`，新请求跳过 0 和最近的 `response_request_id`。`target_system`、`target_component` 指向当前飞控，`control_command` 和 `reset_fault` 各占 1 字节。重发沿用原编号和控制字段。控制器每 100 ms 检查一次，间隔至少 500 ms 重发，含首次最多发送 3 次，总时限为 2000 ms。

| 请求状态 | 进入条件 |
|---|---|
| `Pending` | 首次发送前进入等待状态 |
| `Accepted` | 请求号匹配且 `control_result=0`（`MAV_RESULT_ACCEPTED`） |
| `Failed` | 首次发送失败，或请求号匹配而返回临时拒绝、拒绝、不支持等非零结果 |
| `Unconfirmed` | 等待期间超时、重发失败、会话切换、状态过期、设备断开或控制链路不可用 |

<a id="fcs-monitor"></a>

#### 3.9.5 FCS 监测快照、状态事件与告警

`FuelCellMonitorManager` 监测当前在线的 PX4 飞行器，要求主链路已连接且不处于回放状态。`FUEL_CELL_MONITOR_STATUS`（ID 61003）提供当前快照，`EVENT`（ID 410）提供状态变化。两者按监测会话及异常过程编号（`episode`）关联。

**快照校验与顺序**

快照的 SYSID、COMPID 必须与当前飞行器和飞控组件一致。

| 快照字段 | 接收条件与用途 |
|---|---|
| `monitor_session_id`（`uint64`） | 会话编号非零。切换时重建基准，忽略最近 8 个已结束会话的快照和事件 |
| `time_boot_ms`、`transition_seq`（`uint32`） | 时间差按 32 位回绕计算。拒绝时间倒退、序号变小或两者都未变化的快照 |
| `connection_state`、`link_episode_id` | 连接状态取 0～2。仅状态 2 对应非零链路异常编号，编号不得大于 `transition_seq` |
| `device_state`、`device_episode_id` | 设备状态取 0～15，异常编号不得大于 `transition_seq`。已连接时，状态 0～8 要求编号为 0，9～13 要求非零，14、15 按未知状态处理 |

首次有效快照用 `transition_seq` 建立事件接收下限。早于首帧或属于其他未结束会话的事件先暂存，最多 64 条，超出时丢弃最早的一条。接收首帧后按到达顺序重新检查。只有同一会话、序号大于已接收下限的事件才能推进下限。后续快照更新当前状态，不推进事件下限。链路和设备分别记录最新序号，迟到事件不会覆盖更新的状态。

**事件编号与参数偏移**

`EVENT`（ID 410）的 `event.id` 区分业务事件。CAN 链路事件编号为 `0x01F1E47B`，设备状态事件编号为 `0x01C7E8D1`。`FuelCellMonitorProtocol::decode()` 按小端序解析 `arguments`。其中的转换序号独立于 MAVLink 事件消息自身的 `sequence`。

| 字节偏移 | 字段 | 校验规则 |
|---:|---|---|
| 0～7 | `uint64 session` | 非零监测会话编号 |
| 8～11 | `uint32 sequence` | 非零转换序号 |
| 12～15 | `uint32 previousEpisode` | 上一异常过程编号，不大于转换序号 |
| 16～19 | `uint32 episode` | 当前异常过程编号，不大于转换序号。0 表示无活动异常 |
| 20 | `uint8 previousState` | 链路为 0～2，设备为 0～15 或 255（此前状态未知） |
| 21 | `uint8 state` | 链路为 1～2，设备为 0～15 |
| 22 | `uint8 flags` | 链路固定为 0。设备 bit 0 等于 `previousState == 255`，bit 1 等于 `state ≥ 14`，其余位为 0 |

**提示、语音与去重**

`Vehicle` 将有效状态转换写入消息列表并发出 `fuelCellEventReceived`。`MainWindow::syncFuelCellAlerts()` 将监测模型的提示同步到 `criticalVehicleMessagePopup.fuelAlerts`。

| 类别 | 条件或状态码 | 严重度与显示 |
|---|---|---|
| CAN 通信断开 | `connection_state=2` | `ERROR`，语音播报 |
| 故障停机 | `device_state=9` 或 `10` | `ERROR`，显示阶段并播报 |
| 紧急停机 | `device_state=11` 或 `12` | `CRITICAL`，显示阶段并播报 |
| 输出电流受限 | `device_state=13` | `WARNING`，显示提示 |
| 状态待确认 | 快照过期，或设备状态未知、连接无效 | 已有异常保留严重度并附加“状态待确认”。尚未确定类别时用 `WARNING` |
| 监测数据中断 | 每 100 ms 检查一次，从开始接收或上次有效快照起满 1000 ms 未更新 | `WARNING`。新快照到达后更新提示，并写入 `INFO` 恢复消息 |

同一异常过程只通知一次，类别由未知变为已知时可更新。已通知记录最多 512 条，优先保留仍在持续的过程。与上次提示同类且间隔小于 5000 ms 的新异常合并显示，不重复播报。已知异常类别发生转换时可立即提示。

链路恢复或设备退出异常状态后，已有提示标记“已恢复”或“已退出该状态”。`dismissAlerts()` 关闭当前提示并保留通知记录。重新建立实时接收、监测会话改变或切换飞行器时，重新建立基准和通知记录。

<a id="fcs-telemetry"></a>

#### 3.9.6 机载电脑扩展遥测

`PowerSystemIndicator.qml` 创建 `FuelCellTelemetry`。活动飞行器的 SYSID 大于 0 时，控制器绑定本机 IPv4 临时端口，立即向机载电脑发送 ASCII 请求 `GET FUEL_CELL_TELEMETRY/1`，之后每 500 ms 查询一次。目标地址和端口在“应用设置 → 通信链路 → Fuel Cell Telemetry”编辑。

| 设置或接收环节 | 取值与处理 |
|---|---|
| `FuelCellTelemetry/boxAddress` | 默认 `192.168.144.110`，保存规范的 IPv4 地址，拒绝 `0.0.0.0`、`255.255.255.255` 和组播地址 |
| `FuelCellTelemetry/boxPort` | `uint16`，默认 14602，范围 `[1,65535]` |
| 独立 UDP 接收 | 来源 IP 和端口须与设置一致，单个数据报长度不超过 `MAVLINK_MAX_PACKET_LEN`，MAVLink 帧须通过校验 |
| 原生 MAVLink 接收 | 同时监听 `MAVLinkProtocol::messageReceived`，该入口不检查机载电脑的 UDP 地址和端口 |
| 两种入口共用的身份检查 | `FUEL_CELL_TELEMETRY`（ID 61002），SYSID 等于活动飞行器，COMPID 为 `MAV_COMP_ID_ONBOARD_COMPUTER`（191），`sample.id=0` |
| 时间戳与有效期 | `time_boot_ms` 与上次接收值相同时丢弃。只要值不同就重新计时，包括回退。2000 ms 未更新时清空测量值，仍保留上次时间戳 |
| 重启查询 | 地址、端口或 SYSID 改变时关闭旧连接，清空数值和时间戳。SYSID 大于 0 时重新查询 |

每个新样本重新生成 `values`。仅保留 `valid_flags` 对应位为 1 且数值有限的字段，其余字段显示 `—`。FCS 系统状态和 DCDC 输出电流取自 `FUEL_CELL_STATUS`（ID 61001）。

| 页面字段／QVariantMap 键 | MAVLink 字段／有效位 | 转换与显示单位 |
|---|---|---|
| 入口温度 `inletTemperature` | `inlet_temperature`／bit 1 | 原值，1 位小数，°C |
| 出口温度 `outletTemperature` | `outlet_temperature`／bit 2 | 原值，1 位小数，°C |
| 风机占空比 `fanDuty` | `fan_duty`／bit 3 | 原值，2 位小数，% |
| 入口压力 `inletPressure` | `inlet_pressure`／bit 5 | 原值，2 位小数，kPa |
| 电堆电压 `stackVoltage` | `stack_voltage`／bit 7 | 原值，2 位小数，V |
| 电堆电流 `stackCurrent` | `stack_current`／bit 8 | 原值，2 位小数，A |
| DCDC 状态 `dcdcState` | `dcdc_state`／bit 11 | 原始整数状态码 |
| DCDC 故障 `dcdcFault` | `dcdc_fault`／bit 12 | 原始整数故障码 |
| DCDC 温度 `dcdcTemperature` | `dcdc_temperature_raw`／bit 13 | `raw − 40`，整数 °C |
| 系统子状态 `systemSubstate` | `system_substate`／bit 15 | `uint16` 状态码，0～65535，载荷偏移 48～49，小端序 |

温度、占空比、压力、电堆电压和电流均为 `float`，界面不额外限制数值范围。风机占空比直接使用 0～100 的百分数。DCDC 状态、故障和原始温度为 `uint8`，范围 0～255。温度减 40 后，页面按 −40～215 °C 显示，协议有效位只标识原始字节可用。

<a id="power-source-files"></a>

#### 3.9.7 电源显示与告警代码入口

| 功能 | 源码定位 | 关键职责 |
|---|---|---|
| 顶部电源入口 | [PowerSystemIndicator.qml](custom/src/UI/toolbar/PowerSystemIndicator.qml) | 首块电池绑定、功率、档位、FCS 标记和直连遥测对象 |
| 电源详情 | [PowerSystemIndicatorPage.qml](custom/src/QmlControls/PowerSystemIndicatorPage.qml) | 电池参数、设备控制及测量详情 |
| FCS 控制 | [FuelCellControllerManager.cc](custom/src/FuelCellController/FuelCellControllerManager.cc) | `_requestCommand()`、`_sendRequest()`、`_handleMessage()`、`_poll()` |
| FCS 状态监测 | [FuelCellMonitorManager.cc](custom/src/FuelCellMonitor/FuelCellMonitorManager.cc) | 状态快照、事件顺序和告警过程 |
| FCS 事件字段 | [FuelCellMonitorProtocol.h](custom/src/FuelCellMonitor/FuelCellMonitorProtocol.h) | `EVENT`（ID 410）的业务事件编号、参数偏移、字节序和状态名 |
| 机载电脑扩展遥测 | [FuelCellTelemetry.cc](custom/src/FuelCellTelemetry/FuelCellTelemetry.cc) | `_requestSample()`、`_readSamples()`、`_receive()` 和字段有效位 |
| 机载电脑地址 | [FuelCellTelemetry.SettingsGroup.json](custom/src/Settings/FuelCellTelemetry.SettingsGroup.json)、[FuelCellTelemetrySettings.cc](custom/src/Settings/FuelCellTelemetrySettings.cc)、[LinkSettings.qml](src/UI/AppSettings/LinkSettings.qml) | 目标地址、端口、保存校验及设置入口 |
| 原生事件转发 | [Vehicle.cc](src/Vehicle/Vehicle.cc) | 发送 `fuelCellEventReceived`，`addFuelCellMessage()` 将文本写入 `StatusTextHandler` |
| 原生告警弹窗 | [MainWindow.qml](src/UI/MainWindow.qml) | `syncFuelCellAlerts()` 连接监测模型，关闭时调用 `dismissAlerts()` |
| 产品入口与参数元数据 | [CustomFirmwarePlugin.cc](custom/src/FirmwarePlugin/CustomFirmwarePlugin.cc) | 替换 Battery、插入 Fuel、补充 UAVCAN 电压 Fact 元数据 |
| Fuel 概览与详情 | [FuelStatusIndicator.qml](custom/src/UI/toolbar/FuelStatusIndicator.qml)、[FuelStatusIndicatorPage.qml](custom/src/QmlControls/FuelStatusIndicatorPage.qml) | 百分比区间、剩余数量、单位与字段可见性 |
| 母线告警 | [GeneratorBusVoltageAlert.qml](custom/src/FlightDisplay/GeneratorBusVoltageAlert.qml) | 持续时间确认、恢复和车辆切换 |
| 原生电池测量 | [VehicleBatteryFactGroup.cc](src/Vehicle/FactGroups/VehicleBatteryFactGroup.cc)、[BatteryFact.json](src/Vehicle/FactGroups/BatteryFact.json) | 电池排序、电压累加和电流换算 |
| 原生燃料遥测 | [VehicleFuelStatusFactGroup.cc](src/Vehicle/FactGroups/VehicleFuelStatusFactGroup.cc)、[FuelStatusFact.json](src/Vehicle/FactGroups/FuelStatusFact.json)、[FactMetaData.cc](src/FactSystem/FactMetaData.cc) | 燃料字段、显示精度及 `convertAndValidateRaw()` 数值转换 |
| 原生发电机遥测 | [VehicleGeneratorFactGroup.cc](src/Vehicle/FactGroups/VehicleGeneratorFactGroup.cc) | `_handleGeneratorStatus()` 读取母线电压 |

---

<a id="radar"></a>

### 3.10 Proximity Radar 十方向距离提示

<a id="radar-input"></a>

#### 3.10.1 数据链路与功能入口

`CustomFirmwarePlugin::toolIndicators()` 在 GPS 图标后插入雷达入口。没有 GPS 入口时，雷达排在工具栏列表末尾。活动飞行器的十个方向中，任一方向有有限距离值就显示图标。点击图标可查看各方向距离并修改提示阈值。

<a href="docs/assets/custom-development/diagrams/19-proximity-radar.svg"><img src="docs/assets/custom-development/diagrams/19-proximity-radar.svg" alt="十方向距离测量与接近告警" width="50%" /></a>

`VehicleDistanceSensorFactGroup::handleMessage()` 解码 `DISTANCE_SENSOR`（ID 132）。`current_distance`、`min_distance`、`max_distance` 均为 `uint16`，单位 cm，除以 100 后写入以 m 为单位的 Fact，编码范围 `[0,65535]` 对应 `[0,655.35] m`。FactGroup 的界面通知周期为 250 ms，距离元数据保留 2 位小数。

<a id="radar-directions"></a>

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

每个方向只保留最近一次匹配 `orientation` 的 `current_distance`。多个传感器上报同一方向时，后来的数值覆盖先前数值。`minDistance` 和 `maxDistance` 由每条距离消息更新，不参与当前值裁剪。未列出的方向不会更新表中的十个距离值。

<a id="radar-alerts"></a>

#### 3.10.3 提示阈值、方向判定与闪烁

| 设置项 | 取值与作用 |
|---|---|
| 本地设置键 | `FlyView/proximityRadarAlertDistance`，由 `corePlugin.flyViewCustomSettings` 提供 |
| 类型与范围 | `double`，0.1～100.0 m，保留 1 位小数。默认 5.0 m，Fact 缺失或值非有限时也使用 5.0 m |
| 编辑入口 | 雷达详情 → Alert Settings → Alert Distance。`LabelledFactTextField` 提交后，顶部和详情按新值重新判断，飞控避障参数保持不变 |
| 闪烁周期 | 告警时图标透明度用 400 ms 从 1.0 降至 0.25，再用 400 ms 恢复到 1.0。每 800 ms 循环一次，解除后固定为 1.0 |

顶部和详情共用 `radarModel.entries`。`factInAlert()` 按米比较原始值，详情按 Fact 的 `valueString` 和 `units` 显示。

| 方向距离 `d` | 详情行 | 工具栏 |
|---|---|---|
| `d < 阈值` | 方向和数值标红 | 任一方向满足即红色闪烁，多个方向共用一个图标 |
| `d ≥ 阈值` | 正常显示 | 所有有效方向均满足时恢复常色 |
| 非有限数 | 隐藏该行 | 所有方向均无有效值时隐藏入口 |

例如，前方 340 cm、右侧 720 cm 分别对应 3.40 m 和 7.20 m。只有这两路数据时，默认 5.0 m 阈值使前方标红、图标闪烁。调到 3.0 m 后，两路均正常。各方向没有独立的超时清除机制，停止上报后仍按最后一个有限值比较。切换飞行器后改用新机的距离数据。

<a id="radar-source-files"></a>

#### 3.10.4 代码入口

| 功能 | 源码定位 | 关键实现 |
|---|---|---|
| 注册工具条入口 | [CustomFirmwarePlugin.cc](custom/src/FirmwarePlugin/CustomFirmwarePlugin.cc) | `toolIndicators()` 将雷达插入 GPS 后 |
| 数据与聚合告警 | [ProximityRadarIndicator.qml](custom/src/UI/toolbar/ProximityRadarIndicator.qml) | `entries`、`factAvailable()`、`factInAlert()`、动画 |
| 详情与阈值编辑 | [ProximityRadarIndicatorPage.qml](custom/src/QmlControls/ProximityRadarIndicatorPage.qml) | `radarData` 模型与 Fact 控件 |
| 参数元数据 | [FlyViewCustom.SettingsGroup.json](custom/src/Settings/FlyViewCustom.SettingsGroup.json) | 默认 5 m、0.1～100 m、1 位小数 |
| MAVLink 到 Fact | [VehicleDistanceSensorFactGroup.cc](src/Vehicle/FactGroups/VehicleDistanceSensorFactGroup.cc)、[DistanceSensorFact.json](src/Vehicle/FactGroups/DistanceSensorFact.json) | `DISTANCE_SENSOR`（ID 132）方向匹配、厘米转米与显示精度 |

---

<a id="comms"></a>

### 3.11 通信链路、4G 遥控、初始化资源与 Android USB

<a id="link-endpoints"></a>

#### 3.11.1 通信地址、手动连接与视频端点

**当前链路与在线状态。** [飞行视图右上角](custom/src/FlightDisplay/FlyViewTopRightColumnLayout.qml)的通信图标下方显示 `selectedProfile` 对应的 **Local** 或 **4G**。图标和文字的颜色由 `FlyViewLinkController::connected` 控制。未连接、等待飞控心跳或失联时显示灰色，收到当前链路的有效飞控 `HEARTBEAT`（ID 0）后显示绿色。双向切换时，图标继续显示原链路的实时状态。新链路通过飞控心跳验证后，图标更新为目标方案。

| 方案 | 飞控数传协议与默认对端 | QGC 连接方式 | 第一路 RTSP 预设地址 | SDK 遥控转发 |
|---|---|---|---|---|
| `local` | UDP `192.168.144.125:14550` | 监听 `0.0.0.0:14550` | `rtsp://192.168.144.25:8554/main.264` | 关闭 SDK 遥控转发 |
| 4G（`cellular`） | TCP `119.45.168.211:62154` | QGC 主动连接，系统分配源端口 | `rtsp://119.45.168.211:52154/main.264` | 控制路由和 SDK 输入就绪后转发 |

**4G 网络路径。** 机载 4G 模块把飞控和 FPV 数据送到公网服务器。地面站通过遥控器的联网接口主动连接服务器，数传默认使用 TCP `62154`，图传使用 RTSP `52154`。遥控器可连接有移动数据的手机热点，或使用自身蜂窝网络。天空端网口与 Wi-Fi 同时在线时，Android 路由决定两个公网连接实际使用的出口。切换测试后可从[采集摘要](#link-diagnostics)核对目标地址的路由、QGC 套接字源地址和连接状态。

**通信页操作。** 点击右上角通信图标打开 [FlyViewLinkSettings.qml](custom/src/FlightDisplay/FlyViewLinkSettings.qml)。两行分别显示 Local UDP 和 4G TCP 的目标地址。方案按钮右侧依次为编辑和断开按钮。

| 操作 | 实现 |
|---|---|
| 修改 IP 和端口 | 点击铅笔图标，输入 IPv4 地址和 `1～65535` 的对端端口，点击对勾保存，点击叉号取消。活动链路需先断开，另一条空闲链路可直接编辑。切换期间锁定编辑 |
| 保存并使用地址 | `setEndpoint()` 校验地址及端口，按 `IP:端口` 保存到 `CustomFlyViewLink/localEndpoint` 或 `CustomFlyViewLink/cellularEndpoint`。下次连接和重启后均读取保存值。Local 对端端口决定 UDP 发送目标，地面站的接收端口固定为 `14550` |
| 连接 Local | 点击 Local 行，或在没有活动飞控时点击左上角“已断开，点击手动连接”。[MainStatusIndicator.qml](custom/src/QmlControls/MainStatusIndicator.qml) 与通信页共用 `selectProfile("local")`，直接连接已保存的 Local UDP 对端 |
| 连接 4G | 点击 4G 行或确认右上角弱信号提示，调用 `selectProfile("cellular")`，使用已保存的 TCP 对端。握手与心跳验证见 [3.11.2](#link-routing) |
| 断开 Local 或 4G 数传 | 点击当前行的电源按钮。`disconnectProfile()` 在 4G 正在转发遥控时先通过原 TCP 链路释放 `RC_CHANNELS_OVERRIDE`（ID 70），再关闭所选数传连接。控制器等待 `LinkManager` 移除该连接后回到空闲状态。两路 RTSP 地址、视频源和播放开关均保持原值 |
| 取消正在进行的切换 | 等待心跳时，`pendingProfile` 标识新链路，原链路的断开按钮暂时锁定。点击新链路行的电源按钮，`_discardCandidate()` 关闭本次建立的候选连接，继续使用原数传和视频 |

**视频页。** 与“应用设置 → 视频”共用[两路 RTSP 地址](#video-settings)。地址较长时省略中间部分，点击输入框后可水平滚动。切页或关闭面板时，`finishVideoEdits()` 提交当前内容。编辑数传地址只更新通信配置，新链路通过心跳验证后按上表更新第一路视频。

**应用设置中的通信链路。** 飞行视图通过 `LinkManager` 创建动态连接，应用设置中的通信链路列表由用户维护。产品的 `autoConnectUDP` 默认关闭。[CustomPlugin::init()](custom/src/CustomPlugin.cc) 在加载配置前调用 [removeLegacyDefault()](custom/src/Comms/DefaultCommunicationLinkInstaller.cc) 执行一次迁移。旧版自动创建的首项 `Link0` 具有以下八个字段，全部匹配时删除该项，将后续配置依次前移并更新 `count`。迁移标记为 `CustomFlyViewLink/legacyLocalMigrated`。

| 名称与类型 | 连接选项 | UDP 监听端口 | 目标数量与地址 |
|---|---|---|---|
| `name=local`、`type=TypeUdp` | `auto=false`、`high_latency=false` | `port=14550` | `hostCount=1`、`host0=192.168.144.125`、`port0=14550` |

<a id="link-routing"></a>

#### 3.11.2 方案切换与控制路由

<a href="docs/assets/custom-development/diagrams/20-communication-profile.svg"><img src="docs/assets/custom-development/diagrams/20-communication-profile.svg" alt="Local 与 4G 双向切换及数传断开" width="50%" /></a>

**接管已有链路。** 启动时若已保存的第一路地址与 4G 预设完全一致，初选 4G，否则初选 local。首次选择链路前，`_adoptAvailableLink()` 按 `LinkManager` 列表顺序接管第一条匹配的非转发链路。Local 匹配目标为当前 Local 地址的单目标 UDP 链路或默认 Local 自动监听，4G 匹配当前 4G 地址的 TCP 链路。接管后收到首个有效飞控心跳时，程序按链路校正两个内置视频地址，保留自定义 URL。接管的 4G 链路可显示飞控连接状态，用户在通信页选择 4G 后才启用遥控转发流程。

**手动选择。** 通信页的 `local · UDP` 和 `4G · TCP` 按钮调用 `selectProfile()`。控制器检查是否有多目标 UDP 链路包含当前 Local 对端或旧版 4G UDP 对端，选择 local 时还检查端口 `14550` 是否被其他连接配置占用。有冲突时保留原连接，界面显示“切换失败”，日志记录冲突配置。切换成功后，再选同一方案会复用连接并恢复该方案的第一路视频地址。

<a id="link-quality-prompt"></a>

**图传质量触发切换提示**

[FlyViewLinkController](custom/src/Comms/FlyViewLinkController.cc) 从 [UniRC 图传应答](#unirc-video-link) 读取 `signalQuality`。Local 链路已打开或本次会话已识别飞控时，`_checkSignalQuality()` 在图传状态变化、阈值修改、活动飞控切换时立即检查，另由 250 ms 定时器复核。飞控仍在正常回传心跳时也可以提前提示。

| 条件或操作 | 主视图和通信链路的处理 |
|---|---|
| 有效质量值 ≤ 阈值 | [WeakSignalPrompt.qml](custom/src/FlightDisplay/WeakSignalPrompt.qml) 在飞行视图右上角紧靠控制栏左侧显示“当前通信链路信号较弱，是否切换至 4G 通信链路？”提示框采用非模态布局，主视图可继续操作。默认阈值为 4，质量为 4 时即触发 |
| 点击“确认” | `respondToWeakSignal(true)` 调用 `selectProfile("cellular")`，与通信页选择 4G 共用 TCP 连接、心跳确认和视频切换流程 |
| 点击“取消” | 关闭弹窗，继续使用 Local。同一段弱信号期间只提示一次，仍可在通信页手动选择 4G |
| 有效质量值 > 阈值 | 关闭尚未处理的提示，重新允许下一次提醒。例如默认阈值下，质量按 4 → 2 → 5 → 4 变化时，在首个和最后一个 4 提示 |
| 图传样本过期 | 工具栏显示 `--`，保留本次提示的处理状态。已经打开的确认窗口仍可操作 |
| 正在切换、已选 4G、主动断开 Local 或飞控身份冲突 | 暂停弱信号提醒。回到 Local 后，按当前有效质量值判断 |

**通信页的两个下拉设置**

| 设置 | 默认值及选项 | 生效方式 |
|---|---|---|
| 4G 遥控帧率 | 默认 20 Hz，可选 5、10、20、50 Hz | `overrideRateHzChanged` 连接到 `UniRcOverrideController::setFrameRateHz()`，立即调整 [MAVLink 遥控帧](#cellular-override) 的发送间隔 |
| 图传质量阈值 | 默认 4，可选 −15～30 共 46 个整数 | `setQualityThreshold()` 保存新值并立即比较当前有效质量值。工具栏颜色采用 [3.7.4](#unirc-video-link) 的固定分档 |

两个下拉框每次显示三行，可以上下滚动。选中后即写入 [QSettings](#settings-storage)，再次打开 QGC 时恢复上次选择。

**Local 与 4G 双向切换**

`selectProfile()` 将当前连接留在 `_link`，调用 `_startCandidate()` 和 `_openLink()` 建立目标连接 `_candidate`。两个连接在同一时间段分别接收数据。`_onMessage()` 依据消息所属的 `LinkInterface` 区分心跳来源，原链路的心跳只刷新原链路的在线状态。

| 切换方向 | 建立目标数传与等待心跳 | 收到匹配的飞控心跳后 |
|---|---|---|
| Local → 4G | 使用通信页保存的 4G 对端创建 `TCPConfiguration`。TCP 握手上限为 5 s。握手和心跳验证共用 15 s 时间窗口，期间保留 Local UDP 和当前视频 | 复用通过验证的 TCP 连接，断开原 Local UDP，第一路切换到 `rtsp://119.45.168.211:52154/main.264`。旧连接移除后检查 4G 遥控转发条件 |
| 4G → Local | 创建 `UDPConfiguration`，监听本地 `14550`，发送目标为通信页保存的 Local 对端。等待 UDP 链路的飞控心跳，最长 15 s。原 TCP 链路持续收发，已启用的 4G 遥控在心跳、飞控身份和 SDK 输入有效时继续转发 | 通过原 TCP 连接释放遥控覆盖，启用通过验证的 Local UDP，断开原 4G TCP，第一路切换到 `rtsp://192.168.144.25:8554/main.264` |

**确认与撤销。** 已知原飞控 SYSID 时，目标链路返回的 SYSID 必须与之相同。验证成功后，`_confirmCandidate()` 将已验证的连接交给 `_attachLink()`，发起旧连接断开，进入 `RetiringPrevious` 阶段，最多等待 5 s 让 `LinkManager` 移除旧连接。同一次心跳处理中，`_applyVideoProfile(true)` 更新第一路 RTSP 地址并启用视频。第二路保持原设置。连接创建失败、传输出错、心跳超时或飞控身份不匹配时，`_discardCandidate()` 清理新连接，通信页显示“切换失败”，原数传和视频保持原状态。

**首次连接与断开后重连。** 没有活动数传时，`_createSelectedLink()` 建立用户选择的连接。`_videoProfilePending` 记录本次连接等待同步视频的状态。收到首个有效飞控心跳后，程序更新第一路视频并清除此标记。若 15 s 内没有心跳，已打开的连接继续监听，飞控稍后上电仍可完成连接。后续周期心跳以及同一连接上的心跳恢复均保留用户编辑的视频地址。

**飞控身份与遥控转发**

| 判定 | 实现 |
|---|---|
| 有效心跳 | `MAVLinkProtocol::messageReceived` 向 `_onMessage()` 传递 `HEARTBEAT`（ID 0）。要求 `sysid > 0`、`compid = MAV_COMP_ID_AUTOPILOT1`（1）、`autopilot != MAV_AUTOPILOT_INVALID`。过滤地面站、机载电脑、云台和 ADS-B 设备类型 |
| 已连接飞控失联 | 每 250 ms 检查一次。连续 4 s 未收到有效心跳则标记失联并撤销控制路由。出现第二个飞控身份时停止控制，重新选择链路后再确认身份 |
| 4G 遥控就绪 | 旧连接已移除，4G 连接有效、飞控身份唯一，活动 `Vehicle` 的 SYSID 和默认 COMPID 与目标一致，且 `VehicleLinkManager` 包含该 TCP 链路。`cellularControlReady` 置为真后按 [3.11.3](#cellular-override) 转发 `RC_CHANNELS_OVERRIDE`（ID 70） |

**4G TCP 收发。** 飞行视图创建的 4G 连接将 `customConnectTimeoutMs` 设为 `5000`。`TCPWorker` 在工作线程中异步调用 `connectToHost()`，握手成功后停止计时并通过同一连接收发 MAVLink 字节流。超时、取消或握手失败时关闭套接字并通知 `LinkManager` 清理链路。其他 TCP 配置使用原生的 1 s 连接等待。

**local UDP 收发。** `UDPWorker` 将非空数据报的来源加入 `_sessionTargets`，发送时合并配置目标和本次会话学到的目标，按地址与端口去重。绑定失败时发出断开通知，供 `LinkManager` 清理连接。

默认自动监听若使用 `14550` 且目标为空或正好是 local 端点，切换方案时会暂时关闭该监听，原值保存在 `CustomFlyViewLink/restoreAutoConnectUDP`。正常退出或下次启动时恢复，期间若用户更改开关，则以用户设置为准。方案切换保留第二路 `secondaryRtspUrl`、[A8 SDK](#a8)（默认 `192.168.144.25:37260`）、[Rouke 控制](#rouke)（默认 `192.168.144.110:8888`）和燃料遥测各自的端点。

源码见 [FlyViewLinkController.cc](custom/src/Comms/FlyViewLinkController.cc)、[超时定义](custom/src/Comms/FlyViewLinkController.h)、[TCPLink.cc](custom/src/Comms/TCPLink.cc)、[UDPLink.cc](custom/src/Comms/UDPLink.cc) 和 [LinkManager.cc](src/Comms/LinkManager.cc)。

<a id="cellular-override"></a>

#### 3.11.3 4G 遥控转发与通道释放

Android 端开启 `uniRcChannelControlEnabled` 后，[UniRcChannelController](custom/src/Android/UniRcChannelController.cc) 通过 Bluetooth 或 UART2 接收 UniRC SDK `0x42` 通道帧。每收到一帧有效数据就发出 `rawChannelsReceived`，数值相同也刷新输入时间。各相机和云台另按 [3.7](#unirc) 的规则处理同一帧数据。

**采样频率与发送频率。** UniRC SDK 按 20 Hz 推送 `0x42` 通道帧。通信页的“4G 遥控帧率”控制 QGC 经 TCP 发送 `RC_CHANNELS_OVERRIDE`（ID 70）的目标频率。两次发送之间到达的通道帧会更新最新样本。

| 发送频率 | 最小发送间隔 | SDK 按 20 Hz 连续上报时的取值 |
|---|---|---|
| 5 Hz | 200 ms | 每个发送周期约接收 4 帧，发送最新一帧 |
| 10 Hz | 100 ms | 每个发送周期约接收 2 帧，发送最新一帧 |
| 20 Hz（默认） | 50 ms | 每个发送周期约接收 1 帧，发送当前有效杆量 |
| 50 Hz | 20 ms | 两帧 SDK 输入之间复用最近的有效杆量，原始采样仍为 20 Hz |

切换帧率时，控制器从上次实际发送时刻按新间隔计算下一帧。事件循环延迟时只发送当前最新值。样本有效期从收到 SDK 帧的时刻起算，重复发送沿用原时间戳。

| 环节 | `UniRcOverrideController` 与 `UniRcOverridePolicy` 的处理 |
|---|---|
| 接收 | QGC 处于前台，4G 控制路由就绪，链路已连接且未回放日志。`updateChannels()` 要求恰好 16 个整数，每路均在 `[900,2100]` |
| 调度 | 首个有效样本立即发送。`_tick()` 用 `Qt::PreciseTimer` 单次计时，下一次唤醒取“上次发送时间 + 发送间隔”和“最近样本时间 + 350 ms”中的较早时刻 |
| 编码 | `RC_CHANNELS_OVERRIDE`（ID 70）使用 MAVLink 2 以承载扩展通道。编码沿用该链路的序号和签名状态，随后恢复原协议标志。发送方取 QGC 的 system/component，目标取所选链路识别出的飞控 system/component |
| 正常值 | `chan1_raw`～`chan16_raw` 按 SDK 顺序原样写入，CH17、CH18 均为 `65535`（忽略） |
| 释放值 | CH1～CH8 写 `0`，CH9～CH16 写 `65534`，CH17、CH18 仍为 `65535` |
| 停止条件 | 轮询发现样本已满 `350 ms`、整帧校验失败、SDK 接口关闭、应用离开前台、路由撤销或退出时，清除样本。此前正在转发且旧链路仍可写时尝试发送一次释放帧。恢复后等待新样本 |

**飞控通道映射。** `forwarding=true` 表示正常帧已交给 `writeBytesThreadSafe()`。以 CH15 为例，`UniRcOverridePolicy::packet()` 将 SDK 数组下标 `14` 的值（实机为 `1200` 或 `1700`）原样写入 `chan15_raw`。飞控根据自身的 CH15 映射执行对应功能，飞行视图显示飞控回传的实际模式。

源码见 [UniRcOverrideController.cc](custom/src/Comms/UniRcOverrideController.cc)、[UniRcOverridePolicy.h](custom/src/Comms/UniRcOverridePolicy.h) 和 [CustomPlugin.cc](custom/src/CustomPlugin.cc) 的 `_ensureFlyViewLinkController()`。

<a id="component-metadata"></a>

#### 3.11.4 飞控初始化与说明资源缓存

[InitialConnectStateMachine.h](src/Vehicle/InitialConnectStateMachine.h) 定义 9 个阶段。[初始化进度](src/Vehicle/InitialConnectStateMachine.cc) 按 `(已完成权重 + 当前权重 × 子阶段进度) / 18` 计算。飞控说明资源位于第 4 阶段，飞控参数的实际数值在第 5 阶段单独读取。

| 顺序 | 初始化内容 | 权重 | 完成后的累计进度 |
|---|---|---:|---:|
| 1～3 | 飞控版本 `AUTOPILOT_VERSION`（ID 148）、协议版本 `PROTOCOL_VERSION`（ID 300）、标准模式 `AVAILABLE_MODES`（ID 435），各 1 | 3 | 16.7% |
| 4 | 通用、参数、事件和执行器元数据及翻译 | 5 | 44.4% |
| 5 | 飞控参数值 | 5 | 72.2% |
| 6 | 任务 | 2 | 83.3% |
| 7～9 | 地理围栏、集结点、初始化完成通知，各 1 | 3 | 100% |

**获取资源目录。** 在正常在线主链路上，[ComponentInformationManager.cc](custom/src/Vehicle/ComponentInformation/ComponentInformationManager.cc) 先向 `MAV_COMP_ID_AUTOPILOT1` 请求 `COMPONENT_METADATA`（ID 397）。若未获得有效的元数据 CRC 标记，再请求旧版 `COMPONENT_INFORMATION`（ID 395）。[Vehicle::requestMessage()](src/Vehicle/Vehicle.cc) 用 `COMMAND_LONG`（ID 76）承载 `MAV_CMD_REQUEST_MESSAGE`（命令号 512），`param1` 为所请求的消息 ID。

[CompInfoGeneral::setJson()](src/Vehicle/ComponentInformation/CompInfoGeneral.cc) 读取 `version=1` 的通用元数据。`metadataTypes` 中的条目必须有非空 `uri` 和 `fileCrc` 字段，才能进入支持列表。管理器依次处理其中的参数、事件和执行器类型。

**会话开关。** “应用设置 → 常规 → 飞控说明资源 → 每次连接时联网更新”对应 `ComponentMetadata/ForceRefreshEnabled`，默认 `false`。在线车辆存在主链路且未回放日志、未使用高延迟链路时，`beginVehicleSession()` 首次读取并保存本次会话的开关值。连接期间修改开关，在下一次新建车辆会话时生效。

<a href="docs/assets/custom-development/diagrams/22-metadata-cache.svg"><img src="docs/assets/custom-development/diagrams/22-metadata-cache.svg" alt="飞控说明资源缓存与联网更新" width="50%" /></a>

| 模式 | 元数据 JSON | 翻译索引与语言文件 |
|---|---|---|
| 默认 | 先查主地址、再查备用地址所声明的 CRC 对应的缓存。两者都未命中时才依次尝试主地址、备用地址。若备用地址未提供 `fileCrcFallback`，则从该地址取得的文件仅本次使用 | 索引和语言文件分别查缓存，只下载缺失或校验失败的资源 |
| 每次连接时联网更新 | 跳过主、备用缓存，先请求主地址，失败后尝试可用的备用地址 | 跳过已有副本，重新获取索引和对应语言文件 |

强制更新失败时结束本项下载，保留磁盘副本供关闭开关后的新会话使用。元数据不可用时，状态机继续后续步骤。仅翻译失败时，`_stateRequestComplete()` 仍将本次取得的原文 JSON 交给 `CompInfo::setJson()`。开关持续保存，关闭后新会话可再次使用有效缓存。

| 资源或限制 | 缓存标识与校验 |
|---|---|
| 元数据 | [ComponentInformationCache.cc](custom/src/Vehicle/ComponentInformation/ComponentInformationCache.cc) 在 `QGCCompInfoCache` 中按 LRU 保留最多 50 项。标签 `%08x_%02i_%i` 由飞控声明的 CRC、类型和翻译标志组成。CRC 用于匹配资源，SHA-256 校验解压后的本地文件，内容须为 JSON 对象 |
| 翻译资源 | [ComponentMetadataCache.cc](custom/src/Utilities/FileSystem/ComponentMetadataCache.cc) 将组件、类型、主备 URI 与 CRC 及其有效标志、翻译 URI、系统语言和实际 URL 一并用于生成键。在 `QGCCompInfoFileDownloadCache-resources-v1` 中保存 `version=2`、原始数据、后缀和 SHA-256 |
| 语言匹配 | [ComponentInformationTranslation.cc](src/Vehicle/ComponentInformation/ComponentInformationTranslation.cc) 用 `QLocale::system().name()` 查询索引。缓存校验要求当前语言项含 HTTP(S) URL，TS 文件有 `TS` 根节点，至少一个具名 `context` 含非空译文 |
| 文件上限 | XZ／LZMA 先解压再校验，元数据与翻译内容上限均为 `64 MiB`，持久化的单份原始翻译数据上限也是 `64 MiB` |
| HTTP(S) | [QGCCachedFileDownload.cc](custom/src/Utilities/FileSystem/QGCCachedFileDownload.cc) 对上述需下载的资源使用 `AlwaysNetwork`。单次请求总时限 `15000 ms`，含重定向。通用下载器无数据超时 `30000 ms`，最多重定向 10 次，见 [FileDownloadPolicy.h](custom/src/Utilities/FileSystem/FileDownloadPolicy.h) 和 [QGCFileDownload.cc](custom/src/Utilities/FileSystem/QGCFileDownload.cc) |
| `mftp://` | [FTPManager](src/Vehicle/FTPManager.cc) 经 MAVLink FTP 获取文件。进度回调中若已耗时超过 10 秒、进度低于 50% 且预计总耗时超过 40 秒，取消当前下载，进入后续步骤 |

<a id="android-usb"></a>

#### 3.11.5 Android USB Host 串口

[QGCUsbSerialManager.java](custom/android/src/org/mavlink/qgroundcontrol/QGCUsbSerialManager.java) 分开维护已发现的驱动 `drivers` 和打开端口占用的 `deviceResourcesMap`，因此关闭串口后可以直接重开。UniRC 板载 UART2 走 [3.7](#unirc) 的 POSIX 串口路径。

| 阶段 | 调用入口与行为 |
|---|---|
| 发现 | `updateCurrentDriversLocked()` 调用 `probeCurrentDrivers()`。先匹配默认驱动，对未匹配且具备 CDC ACM 通信类（子类 2）与 CDC 数据接口的设备尝试通用 CDC-ACM 驱动 |
| 授权 | `requestUsbPermission()` 按 `deviceId` 记录等待中的请求，`15000 ms` 内抑制重复请求。`handleUsbPermission()` 记录拒绝结果，后续扫描不重复弹窗，重新插入时清理旧状态 |
| 枚举 | `availableDevicesInfo()` 只返回已授权且含串口的设备，按 `deviceId` 去重。[AndroidSerial.cc](src/Android/AndroidSerial.cc) 通过 JNI 将列表传给 [Qt 串口枚举](src/Android/qtandroidserialport/qserialportinfo_android.cpp) |
| 打开 | `open()` 按设备名找到驱动，取 `getPorts().get(0)`。`openDriver()` 打开 USB 连接和端口，`open()` 再创建 I/O 管理器，随后由 [qserialport_android.cpp](src/Android/qtandroidserialport/qserialport_android.cpp) 设置波特率、数据位、停止位和校验 |
| 收发 | 异步读取由 Java 监听器经 `nativeDeviceNewData` 将字节交给 Qt 缓冲区。Qt 每 `10 ms` 检查缓冲区，有数据时发出 `readyRead`。写入经 `AndroidSerial::write()` 调用 Java 的 `write()` 或 `writeAsync()` |
| 关闭／拔出 | `close()` 调用 `releaseDeviceResources()`，使监听器失效，再停止 I/O 并关闭端口。拔出时另移除驱动和授权记录。[SerialWorker](src/Comms/SerialLink.cc) 每 `1000 ms` 检查端口是否仍在列表中，消失后在所属线程关闭 Qt 端口 |
| 重插 | `handleUsbDeviceAttached()` 对复用同一 `deviceId` 的设备先清理旧资源，再重新探测驱动和申请授权 |

---

<a id="px4"></a>

### 3.12 PX4 固件插件与设备设置

<a id="px4-plugin"></a>

#### 3.12.1 固件选择与插件生命周期

[CustomOverrides.cmake](custom/cmake/CustomOverrides.cmake) 将 `QGC_DISABLE_APM_MAVLINK`、`QGC_DISABLE_APM_PLUGIN`、`QGC_DISABLE_APM_PLUGIN_FACTORY` 和 `QGC_DISABLE_PX4_PLUGIN_FACTORY` 设为 `ON`。产品保留原生 PX4 插件基类，由自己的工厂选择实现。

<a href="docs/assets/custom-development/diagrams/23-px4-integration.svg"><img src="docs/assets/custom-development/diagrams/23-px4-integration.svg" alt="PX4 产品插件与设备设置组件" width="50%" /></a>

| 入口 | 对象与职责 |
|---|---|
| [CustomFirmwarePluginFactory.cc](custom/src/FirmwarePlugin/CustomFirmwarePluginFactory.cc) | 全局工厂 `CustomFirmwarePluginFactoryImp` 声明支持 PX4 和多旋翼。`firmwarePluginForAutopilot()` 实际只判断 `autopilotType`，对 `MAV_AUTOPILOT_PX4` 延迟创建并复用同一 `CustomFirmwarePlugin`，其他类型返回空指针 |
| [CustomFirmwarePlugin.cc](custom/src/FirmwarePlugin/CustomFirmwarePlugin.cc) | 继承 `PX4FirmwarePlugin`，调整飞行模式、工具栏和参数元数据。`autopilotPlugin()` 为每个 `Vehicle` 新建 `CustomAutoPilotPlugin`，以该 `Vehicle` 为父对象 |
| [CustomAutoPilotPlugin.cc](custom/src/AutoPilotPlugin/CustomAutoPilotPlugin.cc) | `vehicleComponents()` 在列表为空、车辆存在、`parametersReady()=true` 且 `_incorrectParameterVersion=false` 时创建组件，逐个调用 `setupTriggerSignals()`。参数读写仍由 `ParameterManager` 负责 |

<a id="px4-modes"></a>

#### 3.12.2 可选飞行模式和设备页面

**模式列表。** 产品在原生 PX4 预置列表中保留以下三种可选模式。其他已知模式仍能按飞控遥测显示。

| 显示名称 | PX4 枚举 | 主模式／子模式 | `custom_mode` |
|---|---|---|---|
| Hold，悬停／暂停 | `AUTO_LOITER` | AUTO=4，LOITER=3 | `0x03040000` |
| Mission，任务 | `AUTO_MISSION` | AUTO=4，MISSION=4 | `0x04040000` |
| Return，返航 | `AUTO_RTL` | AUTO=4，RTL=5 | `0x05040000` |

若飞控提供 `AVAILABLE_MODES`（ID 435），[StandardModes.cc](src/Vehicle/StandardModes.cc) 收齐后会调用 `updateAvailableFlightModes()` 重建模式表。产品按 `custom_mode` 重新设置已列举模式的机型适用性和 `canBeSet`，保留未列举模式的传入属性。[PX4FirmwarePlugin.cc](src/FirmwarePlugin/PX4/PX4FirmwarePlugin.cc) 的 `flightModes()` 再按当前机型过滤，动态列表中的名称取自更新后的映射。

**设备页面。** [QGCCorePlugin.h](src/API/QGCCorePlugin.h) 中 `showAdvancedUI` 的初值为 `true`。属性变化时，`_advancedChanged()` 清空列表并发出 `vehicleComponentsChanged`，下次查询按新设置重新组合[原生 PX4 组件](src/AutoPilotPlugins/PX4/)。

| `showAdvancedUI` | 组件顺序 |
|---|---|
| `false`（普通） | Safety |
| `true`（高级） | Airframe → Sensors → Radio → Flight Modes → Power → Actuators 或 Motors → Safety → Tuning |

高级模式下，若存在执行器对象，先调用 `actuators()->init()`。仅当对象存在且 `showUi()` 为真时显示 Actuators，其余情况显示 Motors。

<a id="px4-indicators"></a>

#### 3.12.3 工具栏、云台能力与参数元数据

| [CustomFirmwarePlugin.cc](custom/src/FirmwarePlugin/CustomFirmwarePlugin.cc) 入口 | 产品行为 |
|---|---|
| `toolIndicators()` | 首次调用时缓存原生列表，移除 RC RSSI，用 `PowerSystemIndicator` 替换 Battery，其后插入 `FuelStatusIndicator`，在 GPS 后插入 `ProximityRadarIndicator`。没有 Battery 时将电源与燃料指示器追加到末尾，没有 GPS 时追加雷达指示器 |
| `hasGimbal()` | 向原生接口声明支持俯仰、偏航，不支持横滚。Rouke 独立的三轴控制见 [3.4](#rouke) |
| `_getMetaDataForFact()` | 对原生接口返回的对应参数元数据设置默认值 `UAVCAN_POW_LOW=47.4 V`、`UAVCAN_POW_CRITI=45.6 V`、`UAVCAN_POW_EMERG=44.4 V`。分组 `UAVCAN`，显示 2 位小数，步进 `0.1 V`，标记需重启飞控。实际参数值和告警见 [3.9](#power) |
| `adjustOutgoingMavlinkMessageThreadSafe()` | `gcs.custom.video.clockdiagnostics` 开启 debug 时，记录原生 `SYSTEM_TIME`（ID 2）的发送方、序号、Unix 微秒和开机毫秒。该日志反映发送队列状态，设备校时结果见 [3.4](#rouke) |

---

<a id="settings"></a>

### 3.13 共享设置、界面布局与翻译

<a id="settings-storage"></a>

#### 3.13.1 设置项的定义与持久化

[SettingsGroup](src/Settings/SettingsGroup.cc) 根据名称读取 `:/json/<名称>.SettingsGroup.json`，由 [DECLARE_SETTINGSFACT](src/Settings/SettingsGroup.h) 在首次访问时创建并保存 `SettingsFact`。JSON 提供类型、默认值、范围和单位，[CustomPlugin::adjustSettingMetaData()](custom/src/CustomPlugin.cc) 可按平台调整默认值。正常运行时，可见设置优先读取本机已保存的值。[SettingsFact](src/FactSystem/SettingsFact.cc) 在 `rawValueChanged` 时写回 `QSettings`。

<a href="docs/assets/custom-development/diagrams/24-settings-binding.svg"><img src="docs/assets/custom-development/diagrams/24-settings-binding.svg" alt="设置持久化与运行状态绑定" width="50%" /></a>

资源名和存储分组由 `DECLARE_SETTINGGROUP` 的两个参数分别指定。例如 `VideoCustom` 使用独立的 JSON 文件，第二路地址与第一路地址仍存放在同一个 `Video` 分组。

| 配置对象 | 分组或完整键名 | 主要设置 |
|---|---|---|
| [Viewer3DSettings](custom/src/Viewer3D/Viewer3DSettings.cc) | `Viewer3D` | 地图来源、模型路径、比例和地理配准，见 [3.1](#viewer3d) |
| [FlyViewCustomSettings](custom/src/Settings/FlyViewCustomSettings.cc) | `FlyView` | `showHeadingCompassBar`、`showGimbalHeadingCompassBar` 默认均为 `false`。`proximityRadarAlertDistance` 默认 `5.0 m`，范围 `[0.1,100.0] m`，保留 1 位小数，见 [JSON 定义](custom/src/Settings/FlyViewCustom.SettingsGroup.json) |
| [GimbalControlSettings](custom/src/Gimbal/GimbalControlSettings.cc) | `GimbalControl` | A8 和 Rouke 控制端点、三轴速度、UniRC 接口、媒体及解码策略，见 [JSON 定义](custom/src/Gimbal/GimbalControl.SettingsGroup.json) |
| [VideoSettings](src/Settings/VideoSettings.cc) | `Video` | 第一路 `rtspUrl`、视频来源、录制容器和容量 |
| [VideoCustomSettings](custom/src/Settings/VideoCustomSettings.cc) | `Video/secondaryRtspUrl` | 默认 `rtsp://192.168.144.100:8554/live`，留空停用第二路 |
| [FuelCellTelemetrySettings](custom/src/Settings/FuelCellTelemetrySettings.cc) | `FuelCellTelemetry` | QML 单例，`boxAddress` 默认 `192.168.144.110`，`saveBoxAddress()` 校验单播 IPv4 地址。`boxPort` 默认 `14602`，范围 `[1,65535]` |
| [FlyViewLinkController](custom/src/Comms/FlyViewLinkController.cc) | `CustomFlyViewLink/localEndpoint`、`CustomFlyViewLink/cellularEndpoint` | Local UDP 和 4G TCP 分别保存 IPv4 地址和对端端口。任一项缺失或无效时，该项使用 [3.11.1 的默认值](#link-endpoints) |
| [FlyViewLinkController](custom/src/Comms/FlyViewLinkController.cc) | `CustomFlyViewLink/overrideRateHz`、`CustomFlyViewLink/qualityThreshold` | 4G 遥控帧率默认 `20`，图传质量阈值默认 `4`。加载时逐项校验合法值，见 [3.11.2](#link-quality-prompt) |
| [AppSettings](src/Settings/App.SettingsGroup.json) | 根键 `appFontPointSize` | `uint32`，允许 `[6,48] pt`，平台初值和缩放见下文 |

“每次连接时联网更新”通过 `corePlugin.metadataResourceRefreshEnabled` 直接读写独立的 `QSettings` 键，生效时机见 [3.11.4](#component-metadata)。

<a id="settings-editing"></a>

#### 3.13.2 多入口编辑、设备确认与配置迁移

| 设置对象 | 编辑时 | 提交后 |
|---|---|---|
| [两路视频地址](#video-settings) | 快捷设置保留正在修改的内容，未编辑时跟随 Fact | 本地 Fact 通知两个页面和对应的视频接收器 |
| [Rouke 三轴速度上限](#rouke-speed-mapping) | 飞行视图设置和 [Rouke 控制页](custom/src/FlightDisplay/RoukeCameraSettings.qml) 使用同一组 Fact | 写入本地设置，控制器按新上限计算后续速度 |
| [相机参数](#rouke-parameters) | 输入框单独保存草稿，确认区保留上次设备值 | `RoukePayloadController` 对可读参数执行写后回读，对仅写参数按成功回执更新确认值 |
| 飞控参数 | 参数编辑器绑定活动飞行器的参数 Fact | `ParameterManager` 发送修改并处理飞控回报 |

**云台与遥控配置迁移。** `GimbalControlSettings` 在创建 Fact 前检查已保存的键。以下版本标记各自小于 1 时执行一次对应检查，完成后写入 1。

| 分组／版本标记 | 检查与写入 |
|---|---|
| `GimbalControl/mt11SdkHostDefaultMigrationVersion` | `mt11SdkHost` 恰为 `192.168.144.25` 时改为 `192.168.144.24` |
| `GimbalControl/uniRcBluetoothAddressMigrationVersion` | `uniRcSdkBluetoothAddress` 缺失或去除首尾空白后为空时，写入 `41:42:9E:3D:A5:D2` |

三轴速度上限每次构造设置组时都按 [3.4.11](#rouke-speed-mapping) 的规则归一化，已保存的数值发生变化时写回。

<a id="settings-layout"></a>

#### 3.13.3 自适应布局与字号

[FlyViewSettings.qml](custom/src/UI/AppSettings/FlyViewSettings.qml) 在飞行功能和仪表面板等设置后加载云台相机与 Viewer3D 设置。以下 `W` 和 `H` 分别代表 [ScreenTools](src/QmlControls/ScreenTools.qml) 的 `defaultFontPixelWidth` 和 `defaultFontPixelHeight`，单位为像素。

| 组件 | 布局规则 |
|---|---|
| [FlyViewSettingsPage.qml](custom/src/UI/AppSettings/FlyViewSettingsPage.qml) | 页宽小于 `60W` 时边距为 `1.5W`，其余为 `3W`。内容宽度为 `min(100W, max(0, 视口宽 − 2 × 边距))`，水平居中、纵向滚动，分组间距 `1.25H` |
| [FlyViewSettingsRow.qml](custom/src/UI/AppSettings/FlyViewSettingsRow.qml) | 行宽小于 `66W` 时标签与控件上下排，其余左右排。默认控件宽 `26W`，列间距 `3W`，行间距 `0.35H`。输入框、开关和下拉框分别通过 `FlyViewFactTextField`、`FlyViewFactSwitch`、`FlyViewFactComboBox` 绑定 Fact |
| [GimbalControlSettingsGroup.qml](custom/src/UI/AppSettings/GimbalControlSettingsGroup.qml) | Android 按 UniRC 接口显示 Bluetooth MAC 或 UART2 信息。CH1～CH16 网格宽度达到 `30W`、`60W`、`90W` 时依次由 1 列增至 2、3、4 列。SDK 路由未激活或对应通道无值时显示 `--` |
| [CameraControlToolTip.qml](custom/src/FlightDisplay/CameraControlToolTip.qml) | 最大宽度 `36W`，内边距 `0.5H`，圆角 `0.35H`，小号字体自动换行。显示时长见[右侧相机栏](#pip-camera) |

[常规设置](custom/src/UI/AppSettings/GeneralSettings.qml) 每次调整 `1 pt`，缩放百分比按 `appFontPointSize / platformFontPointSize × 100` 取整显示。Android 初始字号为 `11 pt`。`Screen.width / realPixelDensity < 120` 时平台基准为 `11 pt`，显示 `100%`，其余使用 `14 pt`，显示 `79%`。桌面首次加载时，JSON 初值 `0` 超出范围，`ScreenTools` 会改用 Qt 默认字体点数并保存。

<a id="settings-translation"></a>

#### 3.13.4 应用翻译与飞控资源翻译

| 文案来源 | 提取、编译与运行时查找 |
|---|---|
| 产品 C++ 与 QML | [custom-lupdate.sh](custom/translations/custom-lupdate.sh) 调用 `lupdate` 提取 `tr()` 和 `qsTr()`，可用 `LUPDATE` 指定工具路径。`custom.ts` 是模板，语言文件如 [custom_zh_CN.ts](custom/translations/custom_zh_CN.ts) 由根工程的 `qt_add_translations()` 编译成 QM。[CustomPlugin::init()](custom/src/CustomPlugin.cc) 对非 `en_US` 的默认区域设置从 `:/i18n` 加载 `custom_` 译者 |
| Settings JSON | [JsonHelper.cc](src/Utilities/JsonHelper.cc) 以 JSON 文件名为上下文，向 [QGCApplication::setLanguage()](src/QGCApplication.cc) 加载的 `qgc_json_` 译者查询 `shortDesc`、`longDesc`、`enumStrings`。[原生提取脚本](translations/qgc-lupdate-json.py) 扫描 `src/`。新增 `custom/src/` 下的 JSON 字段时，需单独核对 `qgc_json_*.ts` 中是否有对应条目，仅在 `custom_zh_CN.ts` 添加同名上下文不会进入该查询路径 |
| 飞控参数与事件说明 | 由飞控提供翻译索引，按系统语言取得 TS 并翻译本次元数据 JSON，下载与缓存见 [3.11.4](#component-metadata) |

设置 JSON 和 QML 资源的注册路径见 [custom.qrc](custom/custom.qrc)，语言文件的构建清单见 [custom/CMakeLists.txt](custom/CMakeLists.txt)。

---

<a id="verification"></a>

## 4. 构建配置与诊断接口

### 4.1 产品构建与 MAVLink 依赖

[根 CMakeLists.txt](CMakeLists.txt) 先载入 [CustomOptions.cmake](cmake/CustomOptions.cmake)，检测到 `custom/` 目录后设置 `QGC_CUSTOM_BUILD=ON`，再载入 [CustomOverrides.cmake](custom/cmake/CustomOverrides.cmake)。[custom/CMakeLists.txt](custom/CMakeLists.txt) 将产品源码、资源和依赖加入应用目标。

| 配置项 | 工程配置 |
|---|---|
| 应用与工具链 | `Custom-QGroundControl`，CMake ≥ 3.25，C++20 |
| 常规构建 | Qt 6.8.3。Android 检查 NDK 26.1，最低 SDK 默认 28 |
| Android 且 `QGC_ENABLE_HERELINK=ON` | Qt 6.6.3，NDK 25.1，最低 SDK 默认 25 |
| 产品 Qt 模块 | 必需 Bluetooth、Quick3D、Quick3DAssetUtils。找到 WebEngineQuick 时启用 Google 3D Maps |
| Viewer3D | `QGC_VIEWER3D=OFF`，由 custom 编译扩展实现并复用原生公共源文件 |
| 视频 | `QGC_ENABLE_GST_VIDEOSTREAMING` 默认 `ON`，RTSP 与 Android MediaCodec 适配见 [3.2](#video) |
| 测试 | `QGC_CUSTOM_BUILD_TESTING` 默认 `OFF`。仅显式开启且 `CMAKE_BUILD_TYPE=Debug` 时将 `QGC_BUILD_TESTING` 和 `BUILD_TESTING` 设为 `ON`。custom 测试还要求非 Android、非 iOS 并提供 Qt Test |

**协议版本。** [src/MAVLink/CMakeLists.txt](src/MAVLink/CMakeLists.txt) 通过 CPM 获取 [团队 c_library_v2](https://github.com/Glados07/c_library_v2.git)，固定提交为 `3b95f158e8f299180b602a18d5e5780f1d8bf0d3`。开启桌面测试后，custom 会先请求同一依赖，应用构建复用该版本。

**方言与枚举。** [MAVLinkLib.h](src/MAVLink/MAVLinkLib.h) 引入团队 `all` 方言，[CustomMAVLink](custom/src/MAVLink/CMakeLists.txt) 将旧枚举名 `GRIPPER_ACTION_RELEASE/GRAB` 分别映射到 `GRIPPER_ACTION_OPEN/CLOSE`，保留取值 `0/1`。

| 消息 | 用途与核对项 |
|---|---|
| `VK_PAYLOAD_DATA_RELAY`（ID 53022） | Rouke 外层载荷声明长度 `132` 字节，`CRC_EXTRA=37`。该长度不含 MAVLink 2 帧头、校验和与签名，线上 payload 可因尾零截断而更短 |
| `FUEL_CELL_CONTROL`（ID 61000）、`FUEL_CELL_STATUS`（ID 61001） | 燃料电池控制请求与状态回传 |
| `FUEL_CELL_TELEMETRY`（ID 61002）、`FUEL_CELL_MONITOR_STATUS`（ID 61003） | 机载电脑扩展遥测与控制器监测，见 [3.9](#power) |

**构建示例。** 在工程根目录执行，示例使用已由桌面 Qt 6.8.3 Kit 配置的 `build/Desktop_Qt_6_8_3-Debug` 目录。第一组构建应用，第二组在同一目录开启并运行 Rouke 专项测试。

```sh
cmake -S . -B build/Desktop_Qt_6_8_3-Debug -DCMAKE_BUILD_TYPE=Debug -DQGC_CUSTOM_BUILD_TESTING=OFF
cmake --build build/Desktop_Qt_6_8_3-Debug --config Debug --parallel 4
```

```sh
cmake -S . -B build/Desktop_Qt_6_8_3-Debug -DCMAKE_BUILD_TYPE=Debug -DQGC_CUSTOM_BUILD_TESTING=ON
cmake --build build/Desktop_Qt_6_8_3-Debug --config Debug --target check_rouke_payload
```

### 4.2 模块验证入口

`check_*` 目标会先构建再执行对应测试。`check_rouke_payload` 依次运行 `RoukeMavlinkTest`、`RoukeProtocolTest`、`RoukePayloadControllerTest` 和 `RoukeGimbalControllerTest`。只需核对 MAVLink 编解码时，可使用[独立测试工程](custom/test/MAVLink/CMakeLists.txt)，将 `ROUKE_UPSTREAM_MAVLINK` 指向上述提交的本地头文件目录。

| 模块 | 构建目标或脚本 | 验证内容 |
|---|---|---|
| Rouke | `check_rouke_payload`、`check_rouke_protocol` | 前者覆盖 ID 53022 编解码、分片重组、LR1／OV 视角切换与超时重试、相机参数与 TOF、三轴速度、CH14 回中、OSDK／PSDK 校时。后者只运行内层协议测试 |
| A8 SDK | `check_siyi_protocol` | SIYI 帧与 CRC、状态探测与重连、参数补查间隔、编码参数、倍率上限、步进和目标确认 |
| 本地媒体 | `check_gimbal_media_session_policy`、`check_gimbal_photo_capture_policy` | 接收器归属、媒体会话、照片来源与结束条件 |
| 云台姿态 | `check_gimbal_center_coordinator`、`check_gimbal_mode_sync` | 控制权、CH10 动作、模式事务和回读 |
| 姿态遥测 | `check_gimbal_heading_telemetry`、`check_gimbal_azimuth_policy`、`check_gimbal_azimuth_provider` | 参考系转换、方位角计算和数据有效期 |
| UniRC SDK | `check_unirc_protocol`、`check_unirc_link_status`、`check_unirc_serial_port` | 通道与图传帧、输入策略、状态超时和串口收发。伪终端用例依赖 Unix |
| 4G 遥控 | `check_unirc_override` | `RC_CHANNELS_OVERRIDE`（ID 70）编码与 CRC、16 路 PWM 原值转发、四档发送间隔、运行时变频、`350 ms` 过期与通道释放 |
| 方案切换 | `check_flyview_link` | [DefaultCommunicationLinkInstallerTest](custom/test/Comms/DefaultCommunicationLinkInstallerTest.cc) 检查旧版 Local 配置识别、保留其他配置和重复启动。[FlyViewLinkControllerTest](custom/test/Comms/FlyViewLinkControllerTest.cc) 检查地址保存、断开与重连、双向切换、候选连接取消与超时、质量阈值、确认与取消、同一段弱信号单次提醒、设置持久化、飞控身份、失败后保留原链路、视频地址和遥控转发时序。[TCPHandshakeTest](custom/test/Comms/TCPHandshakeTest.cc) 在本机回环测试 TCP 收发、拒绝、超时与取消。[UDPFixedPeerTest](custom/test/Comms/UDPFixedPeerTest.cc) 检查固定对端与主动关闭 |
| 燃料电池 | [FuelCellControllerManagerTest](custom/test/FuelCellController/FuelCellControllerManagerTest.cc) | ID 61000／61001 请求、状态确认、重发和会话变化，ID 61002 的 UDP 来源、字段有效位和过期逻辑 |
| 初始化下载 | `check_file_download_recovery` | HTTP 超时、重定向、缓存命中、资源身份、强制刷新和完成回调 |
| 元数据缓存 | `check_component_metadata_cache` | SHA-256、同标签替换、旧缓存迁移、写入和 LRU |
| 视频策略 | `check_a8_rtsp_recovery_policy`、`check_android_h265_decoder_route_policy` | 断流重试、码流格式和解码器候选选择 |
| 解码适配 | [AndroidHardwareAdapterIntegration](custom/test/VideoManager/VideoReceiver/GStreamer/AndroidHardwareAdapterIntegration/README.md) | 独立 qmake 测试，使用主机软件解码器验证 GStreamer 与生产适配器的格式协商。Android 硬解和屏幕首帧须在设备上验证 |
| 相机与链路 UI | [CameraControlPreviewTest.py](custom/test/FlightDisplay/CameraControlPreviewTest.py)、[RoukeCameraControlTest.py](custom/test/FlightDisplay/RoukeCameraControlTest.py) | 用 PySide6 加载生产 QML，以模拟服务检查 PIP、控制栏、参数草稿、共享 Fact 和屏幕边界 |
| 设置布局 | [FlyViewSettingsLayout](custom/test/UI/FlyViewSettingsLayout/README.md) | 多尺寸、字号、主题、通道网格和 Fact 写回 |

`FuelCellControllerManagerTest` 是独立可执行目标，构建后再从 `custom` 子目录运行 CTest。其他已构建测试也可按注册名筛选。

```sh
cmake --build build/Desktop_Qt_6_8_3-Debug --config Debug --target FuelCellControllerManagerTest
ctest --test-dir build/Desktop_Qt_6_8_3-Debug/custom -C Debug -R "^FuelCellControllerManagerTest$" --output-on-failure
```

<a id="link-diagnostics"></a>

### 4.3 遥控器与机载端日志采集

在 Ubuntu 上通过 [rouke-diagnostics-capture.sh](custom/tools/rouke-diagnostics-capture.sh) 分别采集遥控器和远端 Linux 设备。**ADB 的 `start` 和 `fpv-start` 会强制停止并重新启动 QGC。** 为记录首次自动校时，先启动远端采集，再启动遥控器采集。收到“采集已启动并通过独立 ADB 会话检查”后再拔 USB。完整操作顺序见[采集使用说明](custom/tools/rouke-diagnostics-capture-使用说明.md)。

<a href="docs/assets/custom-development/diagrams/25-diagnostics-capture.svg"><img src="docs/assets/custom-development/diagrams/25-diagnostics-capture.svg" alt="遥控器与机载端诊断日志采集" width="50%" /></a>

以下为传给 `bash custom/tools/rouke-diagnostics-capture.sh` 的参数和可选环境变量。

| 命令或变量 | 作用与范围 |
|---|---|
| `ssh-start osdk user@host`、`ssh-start psdk user@host` | 在机载电脑或载荷端启动后台采集，允许使用 SSH 配置别名。每个目标至少需要 `64 MiB` 可用空间 |
| `ssh-status`、`ssh-finish` | 后接与启动时相同的角色和主机，分别查看状态、结束并导出 `rouke-ssh-<role>-*.tar.gz` |
| `fpv-start`、`status`、`finish` | 采集 A8 Mini 切换链路时的数传、RTSP 和 Android 解码日志。启动成功后拔掉 USB，按 local → 4G → local 测试，重新连接 USB 后用 `finish` 导出 |
| `fpv-report <日志目录>` | 用 Python 3 读取已导出目录下的 `device/logcat.txt` 及其轮转文件，离线重建 FPV 摘要和索引 |
| `start`、`status`、`finish` | 依次用于启动遥控器采集、查询状态、结束并导出 `rouke-diagnostics-*.tar.gz`。遥控器至少需 `1 GiB` 可用空间，启动时检查 APK 日志中的 `schema=5` 和 `reservePolicy=ignored` |
| `ROUKE_CAPTURE_SECONDS` | 默认 `1200 s`，范围 `[180,3600] s`。各设备独立计时，到时停止，仍需分别导出 |
| `ROUKE_CAPTURE_OUTPUT_DIR` | Ubuntu 上的导出目录，默认 `$HOME` |
| `ANDROID_SERIAL` | 指定已授权的 ADB 设备 |
| `ROUKE_SSH_PORT` | 可选端口 `[1,65535]`，未设置则沿用 SSH 配置 |
| `ROUKE_CAPTURE_VERBOSE_VIDEO` | 默认 `0`，设为 `1` 增加 GStreamer 视频日志 |

Android 持续采集 `main/system/crash/events` 四个 logcat 缓冲区的全部进程。当前日志加 31 个轮转文件，每个 `16384 KiB`，合计约 `512 MiB`。FPV 测试先看 `fpv-summary.txt`。Rouke 测试先查看 `coverage.txt` 和 SSH 包中的 `capture-status.txt`，确认采集区间、缺项和轮转情况。`observation.txt` 是 Rouke 现场记录模板，填写后需重新打包。

| 记录 | 排查方法 |
|---|---|
| `fpv-summary.txt`、`fpv-timeline.txt` | “4G 网络诊断”按 USB 断开时段统计两个端口的连接事件，对照目标路由、网关邻居和 QGC 套接字源地址。`SYN_SENT` 表示已发起连接、正在等待握手完成，`ESTABLISHED` 表示 TCP 已建立。图传按 RTSP 地址与 `generation` 核对 SDP、RTP 和显示首帧 |
| `fpv-stats.tsv` | 将每次采样列为一行，按进程、地址方案、启动编号、RTP 会话及 SSRC 比较接收包数、缓冲输出、迟到包、参数集和关键帧 |
| `fpv-rtsp.txt`、`fpv-decoder.txt` | 查找 RTSP 协商、RTP 接收、压缩 CAPS、MediaCodec 工厂、解码输出和显示端首帧，结合原始日志核对接收器与时间 |
| `index-video.txt` | 按 URI、接收器和管线代次（`generation`）对照 RTSP 协商、压缩数据首帧、解码器输出和显示端首帧 |
| `index-payload.txt` | 以读取 ISO 为例，按 `session` 和命令串起 `ROUKE_TX`、UDP 写入、`ROUKE_RX cmd` 和 `ROUKE_RX_RESULT`，核对 `ack`、`accepted`、`pendingMatch` 与最终结果 |
| `index-53022-raw.txt` | 查看 `VK_PAYLOAD_DATA_RELAY`（ID 53022）的外层字段、字节样本与累计量，按 `lane/session/sample` 对齐明细 |
| `index-time-sync.txt` | 按 `cycle/target/trigger/serial` 找到同一校时请求和 `result/code`，再核对远端实际时钟 |
| `index-rc.txt` | 根据 SDK 通道值、三轴速度、回中和停止命令定位遥控输入 |
| `index-network.txt` 与网络快照 | 按端口、socket inode 和采样时刻对照套接字绑定、队列、网卡与 UDP 计数 |
| 原始 QGC 日志 | 在 `gcs.custom.flyviewlink` 中用 `Weak local signal prompt` 核对质量、阈值和 SYSID，用 `Weak local signal response` 核对确认或取消。从 local 切到 4G 时，依次查看 `4G candidate connecting`、`4G candidate TCP connected` 及 `4G candidate confirmed` 或 `4G candidate rejected`。通过 `qgc.comms.tcplink` 排查 TCP 错误，通过 `gcs.custom.communicationlink.rcoverride` 核对遥控转发与通道释放 |
| SSH `control.pcap*`、`journal.txt` 和进程快照 | 抓包依赖远端工具与权限，过滤条件为 UDP `8888` 及 TCP `5000/6000/30002/10086`，不覆盖独立校时端口 UDP `14603`。按 PID、程序哈希和端口核对进程及日志 |
| SSH `clock-samples.txt`、`snapshot-start.txt`、`snapshot-finish.txt` | 校时会调整设备的系统时间。同一设备按启动标识和 `uptime` 排序，再看 `epoch/wall` 变化。跨设备用同一命令、目标和报文内容关联 |

**区分收包与业务确认。** [RoukePayloadController.cc](custom/src/Gimbal/RoukePayloadController.cc) 在过滤来源前采集原始样本。`ROUKE_RX_TRANSPORT` 的 `relay` 统计通过来源、外层校验和相应路由检查的 ID 53022 报文，`other` 记录其他 MAVLink 报文。`ROUKE_RX_INNER` 的 `valid` 统计重组完整的内层帧，`matched` 统计通过方向、来源与载荷地址检查的帧。相机命令还需核对业务回执和参数回读。

**原始帧抽样。** [RoukeRawMavlinkTrace.h](custom/src/Gimbal/RoukeRawMavlinkTrace.h) 将 `reserve` 按 `0`、`0xA1`、`0xC1`、其他值分为四组，每组两条明细至少间隔 `1000 ms`，每个入口的跟踪实例合计最多记录 240 个样本。独立 UDP 入口的 `ROUKE_WIRE_FRAME` 保存收到的原始帧，原生链路入口的 `ROUKE_WIRE_PAYLOAD` 保存解析后的载荷，按 `representation` 区分。

**报文总量。** 比较流量时取同一 `lane/session` 的 `ROUKE_WIRE_TOTAL` 计数增量。例如对照视频关闭、开启、再次关闭三个阶段，每阶段记录 30～60 秒，并比较同一参数的请求和回执。
