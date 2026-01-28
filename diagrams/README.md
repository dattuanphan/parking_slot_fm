# SƠ ĐỒ VÀ BIỂU ĐỒ HỆ THỐNG ĐIỀU KHIỂN CỔNG BÃI ĐỖ XE ESP32

Thư mục này chứa các sơ đồ và biểu đồ mô tả cơ sở lý thuyết phần cứng và phần mềm của hệ thống.

## 📊 DANH SÁCH CÁC SƠ ĐỒ

### 1. Sơ Đồ Khối Tổng Quan
**File:** `01_so_do_khoi_tong_quan.svg`
- Mô tả tổng quan các thành phần phần cứng
- Kết nối giữa ESP32 và các module ngoại vi
- Luồng dữ liệu cơ bản

### 2. Sơ Đồ Kết Nối GPIO
**File:** `02_so_do_ket_noi_gpio.svg`
- Chi tiết kết nối GPIO của ESP32
- Chân kết nối cho từng thiết bị
- Phân loại bus (SPI, I2C, PWM)
- Chú thích màu sắc cho từng loại kết nối

### 3. Luồng Dữ Liệu Hệ Thống
**File:** `03_luong_du_lieu_he_thong.svg`
- Quy trình xử lý từ đầu đến cuối
- Các bước khởi tạo hệ thống
- Luồng xử lý thẻ RFID
- Xử lý response từ server

### 4. Giao Tiếp SPI với RC522
**File:** `04_giao_tiep_spi_rc522.svg`
- Nguyên lý giao tiếp SPI
- Kết nối 2 RC522 trên cùng bus SPI
- Dạng sóng tín hiệu SPI
- Giải thích CS (Chip Select)

### 5. Flowchart - Quy Trình Xử Lý
**File:** `05_flowchart_quy_trinh_quyet_thiet.svg`
- Flowchart chi tiết quy trình xử lý thẻ RFID
- Các quyết định (decision) và xử lý exit_code
- Vòng lặp chính của hệ thống

### 6. Activity Diagram
**File:** `06_activity_diagram.svg`
- Sơ đồ hoạt động với swimlanes
- Các hoạt động song song
- Tương tác giữa các thành phần
- Fork/Join cho các task đồng thời

### 7. Component Diagram
**File:** `07_component_diagram.svg`
- Kiến trúc phần mềm
- Các component và interface
- Port và dependency
- Mối quan hệ giữa các module

### 8. Sequence Diagram
**File:** `08_sequence_diagram.svg`
- Quy trình tương tác theo thời gian
- 5 phase: Khởi tạo, Phát hiện thẻ, Xử lý, Server, Phản hồi
- Message flow giữa các actor
- Activation boxes cho các hoạt động

### 9. Flowchart - Khởi Tạo Hệ Thống
**File:** `09_flowchart_khoi_tao_he_thong.svg`
- Quy trình khởi tạo hệ thống (app_main)
- Thứ tự khởi tạo: NVS → WiFi → SNTP → MQTT → I2C → LCD → Servo → RC522
- Kiểm tra kết nối WiFi và MQTT với retry mechanism
- Đăng ký event handlers và bắt đầu quét thẻ

### 10. Flowchart - Xử Lý Thẻ RFID
**File:** `10_flowchart_xu_ly_rfid.svg`
- Quy trình xử lý khi phát hiện thẻ RFID
- Event callback: on_picc_state_changed()
- Xác định cổng (Entry/Exit)
- Map RFID UID → Biển số xe
- Tạo JSON payload và publish MQTT

### 11. Flowchart - Xử Lý Exit Code
**File:** `11_flowchart_xu_ly_exit_code.svg`
- Quy trình xử lý exit_code từ server
- 5 trường hợp: -1 (Error), 1 (Success), 2 (Inactive), 3 (Not Entry), 4 (Plate Mismatch)
- Điều khiển LCD và Servo theo từng exit_code
- Timer tự động đóng cổng sau 10 giây (exit_code = 1)

### 12. Flowchart - Điều Khiển Servo
**File:** `12_flowchart_dieu_khien_servo.svg`
- Giải thuật tính toán PWM cho servo
- Công thức: angle → ratio → pulse width → duty cycle
- Quy trình timer tự động đóng cổng
- Ví dụ tính toán với góc 90°

### 13. Flowchart - Kết Nối WiFi
**File:** `13_flowchart_wifi_connection.svg`
- Quy trình kết nối WiFi với retry mechanism
- Event handlers: STA_START, STA_DISCONNECTED, GOT_IP
- Tối đa 10 lần retry khi mất kết nối
- Sử dụng Event Group để đồng bộ trạng thái

## 🎨 MÀU SẮC VÀ KÝ HIỆU

### Màu sắc trong sơ đồ:
- **Xanh dương (#3498db)**: Component chính, Process
- **Đỏ (#e74c3c)**: ESP32, Start/End node
- **Xanh lá (#27ae60)**: Success, Return message
- **Vàng (#f39c12)**: Decision, MQTT Broker
- **Tím (#9b59b6)**: I/O, RFID Card
- **Cam (#e67e22)**: SPI Bus, Warning

### Ký hiệu:
- **Hình chữ nhật bo góc**: Process/Activity
- **Hình thoi**: Decision
- **Hình elip**: Start/End
- **Mũi tên**: Luồng dữ liệu/điều khiển
- **Đường đứt nét**: Dependency, Return
- **Hộp kích hoạt**: Activation box (Sequence)

## 📖 CÁCH SỬ DỤNG

1. **Xem sơ đồ**: Mở file SVG bằng trình duyệt web hoặc editor hỗ trợ SVG
2. **In ấn**: Các sơ đồ được thiết kế với độ phân giải cao, có thể in ra giấy A4 hoặc A3
3. **Chỉnh sửa**: Sử dụng Inkscape, Adobe Illustrator hoặc editor SVG khác

## 🔧 CÔNG CỤ ĐỀ XUẤT

- **Xem**: Chrome, Firefox, Edge (hỗ trợ SVG tốt)
- **Chỉnh sửa**: Inkscape (miễn phí), Adobe Illustrator
- **Chuyển đổi**: Có thể export sang PNG, PDF từ các tool trên

## 📝 GHI CHÚ

- Tất cả sơ đồ được tạo bằng SVG (Scalable Vector Graphics)
- Kích thước viewBox được tối ưu cho màn hình và in ấn
- Font chữ: Arial (fallback: sans-serif)
- Màu sắc tuân theo Material Design Color Palette

## 🔄 CẬP NHẬT

Khi có thay đổi trong code hoặc phần cứng, cần cập nhật các sơ đồ tương ứng:
- Thay đổi GPIO → Cập nhật `02_so_do_ket_noi_gpio.svg`
- Thay đổi logic → Cập nhật `05_flowchart_quy_trinh_quyet_thiet.svg` và `08_sequence_diagram.svg`
- Thêm component → Cập nhật `07_component_diagram.svg`

---

**Tạo bởi:** Auto (AI Assistant)  
**Ngày:** 2024  
**Phiên bản:** 1.0

