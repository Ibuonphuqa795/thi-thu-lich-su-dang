# Chỉnh sửa bài thi

Toàn bộ ứng dụng nằm trong một tệp `index.html`: không có bước đóng gói, không có phần phụ thuộc phải cài.

```
.
├── index.html         Giao diện, câu hỏi, cảnh 3D
├── README.md          Trang giới thiệu
├── CONTRIBUTING.md    Tài liệu này
├── manifest.webmanifest  Tên và biểu tượng khi thêm vào màn hình chính
├── images/            Ảnh minh họa, biểu tượng ứng dụng
└── vendor/            Thư viện three.js dùng cho cảnh 3D
```

## Chạy trên máy

```bash
git clone https://github.com/Ibuonphuqa795/thi-thu-lich-su-dang.git
cd thi-thu-lich-su-dang
python3 -m http.server 8000
```

Sau đó mở `http://localhost:8000`.

## Sửa hoặc thêm câu hỏi

Câu hỏi nằm trong `window.CAU_HOI.bank`, ở đầu phần thân của `index.html`. Mỗi câu là một mảng:

```js
[
  "c1-01",             // mã câu, không được trùng
  1,                   // chương: 1, 2 hoặc 3
  1897,                // năm, dùng để xếp câu vào chặng
  "Bối cảnh, giai cấp, mâu thuẫn xã hội",   // chủ đề
  "Nội dung câu hỏi",
  ["Phương án 1", "Phương án 2", "Phương án 3", "Phương án 4"],
  0,                   // vị trí đáp án đúng, đếm từ 0
  "Giải thích đáp án",
  "tr. 39",            // trang giáo trình
  "caitri"             // nhóm ý: hai câu cùng nhóm không vào chung một đề
]
```

## Mở thẳng một công trình

Thêm vào cuối đường link: `#1`, `#2`, `#3a`, `#3b` hoặc `#4`. Ví dụ: [`#3b`](https://ibuonphuqa795.github.io/thi-thu-lich-su-dang/#3b) mở Địa đạo Củ Chi. Khi mở bằng cách này, bài đang làm dở không được lưu.

## Âm thanh

Âm thanh được tổng hợp bằng Web Audio trong khối `AM` của `index.html`, không dùng bản ghi hay bản nhạc nào. Tiếng nền của từng cảnh nằm trong `CANHAM`; độ to chung là `MUC`.

## Công nghệ

HTML, CSS, JavaScript thuần, [three.js](https://threejs.org/) 0.160, GLSL. Trang được phục vụ bằng GitHub Pages từ nhánh `main`.

[Về trang giới thiệu](README.md)
