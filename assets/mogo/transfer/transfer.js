/* SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * Adapted from mogo-e4p/components/wifi_transfer/upload.html for X7pro. */
// 仅捕获初始静态节点；文件名、签名等后来插入的内容不翻译。/ Capture initial markup only, never later filenames or signatures.
const webCopy = {
  "常规壁纸": ["一般桌布", "Wallpapers"],
  "透明书封": ["透明書封", "Book Covers"],
  "阅读背景": ["閱讀背景", "Reading Backgrounds"],
  " · 未完成 ": [" · 未完成 ", " • Not completed "],
  " · 等待 ": [" · 等待 ", " • Waiting "],
  " · 等待写入结果": [" · 等待寫入結果", " • Waiting for writing results"],
  " · 跳过 ": [" · 跳過 ", " • Skipping "],
  " 不变）": [" 不變）", " (No change)"],
  " 个 UTF-8 字节（含扩展名）": [" 個 UTF-8 位元組（含副檔名）", " UTF-8 bytes including the extension"],
  " 个 UTF-8 字节（含扩展名）。同名文件上传前确认。": [" 個 UTF-8 位元組（含副檔名）。同名檔案上傳前確認。", " UTF-8 bytes including the extension. Confirm before replacing an existing file."],
  " 个已跳过": [" 個已跳過", " skipped"],
  " 个文件到 /": [" 個檔案到 /", " files to /"],
  " 个文件已处理": [" 個檔案已處理", " files processed"],
  " 个未完成": [" 個未完成", " Not completed"],
  " 中的保存名称，不会更改本地文件。": [" 中的儲存名稱，不會更改本地檔案。", " on the reader, not the local file."],
  " 副本": [" 副本", " Copy"],
  " 副本$1": [" 副本$1", " Copy $1"],
  " 的更多操作": [" 的更多操作", " actions"],
  " 项": [" 項", " Item"],
  " 项 · ": [" 項 · ", " Item: "],
  " 项 · 按选择顺序": [" 項 · 按選擇順序", " items · In selection order"],
  " 项 · 每页最多 20 项": [" 項 · 每頁最多 20 項", " items · Up to 20 per page"],
  "684 × 1216 像素": ["684 × 1216 畫素", "684 x 1216 pixels"],
  "684 × 1216 锁屏裁剪预览，方向键移动图片": ["684 × 1216 鎖定畫面裁剪預覽，方向鍵移動圖片", "684 x 1216 Screen crop preview, direction keys moving pictures"],
  "JPG、PNG 及浏览器支持的图片": ["JPG、PNG 及瀏覽器支援的圖片", "Images supported by JPG, PNG and browser"],
  "SSID须为1至32字节；密码留空，或8至63个ASCII字符、64位十六进制密钥": ["SSID須為1至32位元組；密碼留空，或8至63個ASCII字元、64位十六進位制金鑰", "SSID: 1–32 bytes. Leave the password empty, or enter 8–63 ASCII characters or 64 hex digits."],
  "TF 卡剩余 ": ["TF 卡剩餘 ", "TF Card Remaining "],
  "TF 卡剩余空间不足": ["TF 卡剩餘空間不足", "Not enough space on the TF card"],
  "TF 卡存储": ["TF 卡儲存", "TF Card Storage"],
  "TF 卡尚未就绪": ["TF 卡尚未就緒", "TF card not ready"],
  "TF 卡已就绪 · 剩余 ": ["TF 卡已就緒 · 剩餘 ", "TF card ready · Remaining "],
  "TF 卡未就绪": ["TF 卡未就緒", "TF card not ready"],
  "TF 卡根目录": ["TF 卡根目錄", "TF card root"],
  "TF 卡空间不足": ["記憶卡空間不足", "Not enough space on the TF card"],
  "TF 卡空间不足或读写失败": ["TF 卡空間不足或讀寫失敗", "TF card full or read/write failed"],
  "WiFi 传书": ["WiFi 傳書", "Wi-Fi transfer"],
  "WiFi 连接": ["WiFi 連線", "WiFi Connection"],
  "mogo / 让阅读回到阅读": ["mogo / 讓閱讀回到閱讀", "mogo / Made for reading"],
  "mogo · WiFi 传书": ["mogo · WiFi 傳書", "mogo · Wi-Fi transfer"],
  "上一级": ["上一級", "Up one level"],
  "上一页": ["上一頁", "Previous"],
  "上传与传输状态": ["上傳與傳輸狀態", "Upload and Transfer Status"],
  "上传失败": ["上傳失敗", "Upload Failed"],
  "上传速率": ["上傳速率", "Upload Rate"],
  "下一页": ["下一頁", "Next"],
  "不经过云端服务器": ["不經過雲端伺服器", "No cloud server."],
  "主导航": ["主導航", "Main Navigation"],
  "书籍": ["書籍", "Books"],
  "书籍、字体与图片，都在你的 TF 卡里。": ["書籍、字型與圖片，都在你的 TF 卡里。", "Your books, fonts and images stay on your TF card."],
  "仅修改设备 /": ["僅修改裝置 /", "Changes only the filename in /"],
  "任意文件格式": ["任意檔案格式", "Any file type"],
  "传输结束": ["傳輸結束", "Transfer complete."],
  "传输结束 · 有未完成项": ["傳輸結束 · 有未完成項", "Transfer over · There's an incomplete item"],
  "传输长时间无响应，请检查设备文件后重试": ["傳輸長時間無響應，請檢查裝置檔案後重試", "Transfer timed out. Check the files on the reader before retrying."],
  "传输队列": ["傳輸佇列", "Transfer queue"],
  "位置：/": ["位置：/", "Location: /"],
  "你的下一张锁屏": ["你的下一張鎖定畫面", "Your next lock screen."],
  "保存": ["儲存", "Save"],
  "保存到 /": ["儲存到 /", "Save to /"],
  "保存后重启仍会保留，留空保存即可隐藏。": ["儲存後重啟仍會保留，留空儲存即可隱藏。", "Saved across restarts. Save an empty signature to hide it."],
  "保存失败": ["儲存失敗", "Save Failed"],
  "保存并重试": ["儲存並重試", "Save and try again"],
  "保存签名": ["儲存簽名", "Save signature"],
  "保存网络失败，原配置未主动清除，请重试": ["儲存網路失敗，原配置未主動清除，請重試", "Failed to save network. The original configuration was not manually cleared, please try again"],
  "保持墨水屏停留在传输页面": ["保持墨水屏停留在傳輸頁面", "Keep the ink screen on the transfer page"],
  "修改保存名称": ["修改儲存名稱", "Modify Save Name"],
  "全部 ": ["全部 ", "All "],
  "全部文件": ["全部檔案", "All Files"],
  "共 ": ["共 ", "Total "],
  "关闭": ["關閉", "Close"],
  "内存不足": ["記憶體不足", "Memory deficit"],
  "写下你的签名": ["寫下你的簽名", "Write your signature."],
  "准备传输": ["準備傳輸", "Ready for transmission."],
  "删除": ["刪除", "Delete"],
  "删除所选文件": ["刪除所選檔案", "Remove Selected File"],
  "刷新目录和存储状态": ["重新整理目錄和儲存狀態", "Refresh Directory and Storage"],
  "单文件不超过 ": ["單檔案不超過 ", "Maximum file size: "],
  "即将发送 · ": ["即將傳送 · ", "Sending: "],
  "取消": ["取消", "Cancel"],
  "取消选择": ["取消選擇", "Unselect"],
  "同名文件已存在，请选择替换或跳过": ["同名檔案已存在，請選擇替換或跳過", "File with the same name already exists, choose to replace or skip"],
  "名称": ["名稱", "Name"],
  "名称不能包含斜杠或特殊符号": ["名稱不能包含斜槓或特殊符號", "Name cannot contain slash or special symbol"],
  "名称无效，请检查空格、斜杠或特殊符号": ["名稱無效，請檢查空格、斜槓或特殊符號", "Name is invalid. Check spaces, slashes or special symbols"],
  "图书不存在": ["圖書不存在", "Book not found"],
  "图片": ["圖片", "Images"],
  "图片仍过大，请换一张图片": ["圖片仍過大，請換一張圖片", "The picture's still too big. Please change it."],
  "图片尺寸无效": ["圖片尺寸無效", "Image size invalid"],
  "图片已上传，但设置锁屏壁纸失败": ["圖片已上傳，但設定鎖定畫面桌布失敗", "Image uploaded, but could not set the wallpaper"],
  "在墨水屏顶部居中显示。": ["在墨水屏頂部居中顯示。", "Shown at the top center of the reader."],
  "在阅读的页眉，留下一句话。": ["在閱讀的頁首，留下一句話。", "Add a personal note to the reader header."],
  "墨水屏签名效果示意": ["墨水屏簽名效果示意", "Signature preview on the reader"],
  "壁纸上传失败": ["桌布上傳失敗", "Failed to upload wallpaper"],
  "复制": ["複製", "Copy"],
  "大小": ["大小", "Size"],
  "字体": ["字型", "Fonts"],
  "文件已改名或移动，但关联数据未保存": ["檔案已重新命名或移動，但關聯資料未儲存", "File renamed or moved, but related data could not be saved"],
  "存储空间不足或写入失败": ["儲存空間不足或寫入失敗", "Storage space is insufficient or writing failed"],
  "定位当前": ["定位當前", "Show current file"],
  "居中重置": ["居中重置", "Reset to center"],
  "展开列表": ["展開列表", "Expand List"],
  "已保存 ": ["已儲存 ", "Saved "],
  "已处理 ": ["已處理 ", "Processed "],
  "已完成": ["已完成", "Completed"],
  "已完成 ": ["已完成 ", "Completed "],
  "已设为壁纸锁屏": ["已設為桌布鎖定畫面", "Lock screen wallpaper set"],
  "已跳过": ["已跳過", "Skipped"],
  "已选 ": ["已選 ", "Selected "],
  "当前操作不支持该文件": ["當前操作不支援該檔案", "This file is not supported by the current operation"],
  "快捷目录": ["快捷目錄", "Quick folders"],
  "我的墨水屏": ["我的墨水屏", "My reader"],
  "所选 ": ["所選 ", "Selected "],
  "把喜欢的画面，留在每一次合书之后。": ["把喜歡的畫面，留在每一次合書之後。", "Choose an image to see when you close your book."],
  "按选择顺序排列的传输记录": ["按選擇順序排列的傳輸記錄", "Transmission records in order of selection"],
  "接收配置超时，请重试": ["接收配置超時，請重試", "Receive configuration timed out, please try again"],
  "搜索本页文件": ["搜尋本頁檔案", "Search for this page file"],
  "操作参数无效": ["操作引數無效", "Operation parameter is invalid"],
  "操作失败": ["操作失敗", "Operation failed"],
  "操作失败，请重试": ["操作失敗，請重試", "Operation failed, please try again"],
  "收起列表": ["收起列表", "Collapse List"],
  "文件": ["檔案", "Files"],
  "文件为空": ["檔案為空", "File is empty"],
  "文件传输": ["檔案傳輸", "File transfer"],
  "文件列表": ["檔案列表", "File List"],
  "文件只保存在墨水屏": ["檔案只儲存在墨水屏", "Files stay on the reader"],
  "文件名": ["檔名", "File name"],
  "文件名、格式或请求无效": ["檔名、格式或請求無效", "Invalid filename, format or request"],
  "文件名仍然过长，请再缩短一些": ["檔名仍然過長，請再縮短一些", "The filename is still too long. Please shorten it a little bit."],
  "文件名最多 ": ["檔名最多 ", "Maximum filename "],
  "文件名最多 %u 个 UTF-8 字节（含扩展名）": ["檔名最多 %u 個 UTF-8 位元組（含副檔名）", "Maximum filename %u Bytes of UTF-8 (including extensions)"],
  "文件名称": ["檔名稱", "File Name"],
  "文件名过长：": ["檔名過長：", "File name too long:"],
  "文件名（扩展名 ": ["檔名（副檔名 ", "Filename (Extension) "],
  "文件夹": ["資料夾", "Folder"],
  "文件已保存，状态更新失败：": ["檔案已儲存，狀態更新失敗：", "File saved, status update failed:"],
  "文件或目录不存在": ["檔案或目錄不存在", "File or directory does not exist"],
  "文件操作": ["檔案操作", "File actions"],
  "文件格式不支持": ["檔案格式不支援", "File Format Not Supported"],
  "文件超过上限": ["檔案超過上限", "File too large"],
  "文件超过单文件上限": ["檔案超過單檔案上限", "File exceeds the size limit"],
  "文件路径无效": ["檔案路徑無效", "File Path Invalid"],
  "文件路径过长": ["檔案路徑過長", "File Path Too Long"],
  "新建文件夹": ["新建資料夾", "New Folder"],
  "无法读取存储状态": ["無法讀取儲存狀態", "Could not read storage status"],
  "无法读取签名": ["無法讀取簽名", "Cannot read signature"],
  "无法遗忘网络，请重试": ["無法遺忘網路，請重試", "Can't forget the network. Please try again."],
  "暂无传输": ["暫無傳輸", "No transfer at present"],
  "暂无传输记录": ["暫無傳輸記錄", "No transmission record yet."],
  "最多 63 字节，约 21 个汉字": ["最多 63 位元組，約 21 個漢字", "Up to 63 bytes, about 21 Chinese characters"],
  "未完成": ["未完成", "Not completed"],
  "未检测到 TF 卡，请插卡后重新进入传输页面": ["未檢測到 TF 卡，請插卡後重新進入傳輸頁面", "TF card not detected, please re-enter the transfer page after you plug in"],
  "本地 WiFi 传输": ["本地 WiFi 傳輸", "Local WiFi Transfer"],
  "本批完成": ["本批完成", "Batch complete"],
  "本批已处理 ": ["本批已處理 ", "Processed in this batch: "],
  "本批文件处理进度": ["本批檔案處理進度", "Transfer progress for this batch"],
  "本页匹配 ": ["本頁匹配 ", "Page Match "],
  "本页名称升序排列": ["本頁名稱升序排列", "Sort names A to Z"],
  "本页名称排序": ["本頁名稱排序", "Sort by name"],
  "本页名称降序排列": ["本頁名稱降序排列", "Sort names Z to A"],
  "本页没有匹配的文件": ["本頁沒有匹配的檔案", "There are no matching files on this page"],
  "正在上传": ["正在上傳", "Uploading"],
  "正在上传或切换网络，请稍后重试": ["正在上傳或切換網路，請稍後重試", "Uploading or switching the network, please try again later"],
  "正在传输，请完成后再设置签名": ["正在傳輸，請完成後再設定簽名", "Transferring. Please set the signature when it's finished."],
  "正在保存…": ["正在儲存…", "Saving..."],
  "正在制作 684 × 1216 壁纸…": ["正在製作 684 × 1216 桌布…", "Making 684 x 1216 wallpapers..."],
  "正在读取图片…": ["正在讀取圖片…", "Reading pictures..."],
  "正在读取存储状态…": ["正在讀取儲存狀態…", "Reading storage status..."],
  "正在读取目录…": ["正在讀取目錄…", "Reading directory..."],
  "正在读取签名…": ["正在讀取簽名…", "Reading signature..."],
  "正在读取设备状态…": ["正在讀取裝置狀態…", "Reading device status..."],
  "正在连接…": ["正在連線…", "Connecting..."],
  "此图片无法读取，请换一张": ["此圖片無法讀取，請換一張", "This image cannot be read. Please change it."],
  "浏览 TF 卡": ["瀏覽 TF 卡", "Browse TF Cards"],
  "浏览器无法生成裁剪图片": ["瀏覽器無法生成裁剪圖片", "The browser could not generate a crop image"],
  "添加": ["新增", "Add"],
  "添加书籍": ["新增書籍", "Add books"],
  "添加其他文件": ["新增其他檔案", "Add other files"],
  "添加图片": ["新增圖片", "Add images"],
  "添加字体": ["新增字型", "Add fonts"],
  "添加文件": ["新增檔案", "Add files"],
  "清除记录": ["清除記錄", "Clear Record"],
  "热点连接": ["熱點連線", "Hotspot Connection"],
  "状态栏签名": ["狀態列簽名", "Status bar signature"],
  "目录不存在或无法读取": ["目錄不存在或無法讀取", "Directory does not exist or cannot be read"],
  "目录地址无效": ["目錄地址無效", "Invalid directory path"],
  "目录地址过长": ["目錄地址過長", "Directory path too long"],
  "目录读取失败": ["目錄讀取失敗", "Could not read directory"],
  "目标文件已存在": ["目標檔案已存在", "Target file already exists"],
  "确认删除": ["確認刪除", "Confirm deletion"],
  "第 ": ["第 ", "Item "],
  "等待中": ["等待中", "Waiting"],
  "等待确认": ["等待確認", "Waiting for confirmation"],
  "等待设备确认": ["等待裝置確認", "Waiting for device confirmation"],
  "签名不能包含换行或控制字符": ["簽名不能包含換行或控制字元", "Signature cannot contain line breaks or control characters"],
  "签名保存或读取失败，请重试": ["簽名儲存或讀取失敗，請重試", "Could not read or save the signature. Try again."],
  "签名内容": ["簽名內容", "Signature Contents"],
  "签名已保存，mogo 状态栏已更新": ["簽名已儲存，mogo 狀態列已更新", "Signature saved, mogo status bar updated"],
  "签名已清除": ["簽名已清除", "Signature cleared"],
  "签名效果示意": ["簽名效果示意", "Signature preview"],
  "签名最多63字节，不能含换行或控制字符": ["簽名最多63位元組，不能含換行或控制字元", "Use up to 63 bytes. No newlines or control characters."],
  "签名过长，最多63字节（约21个汉字）": ["簽名過長，最多63位元組（約21個漢字）", "Sign too long, up to 63 bytes (approximately 21 Chinese)"],
  "类型": ["型別", "Type"],
  "缩放图片": ["縮放圖片", "Scale Images"],
  "网络正在切换，请稍后重试": ["網路正在切換，請稍後重試", "The network is switching. Please try again later."],
  "网络正在切换，请连接后重试": ["網路正在切換，請連線後重試", "The network is switching. Please try again after connecting"],
  "网络配置正文长度无效": ["網路配置正文長度無效", "Network Configuration Body Length Invalid"],
  "计算中…": ["計算中…", "Calculating..."],
  "记录可滚动查看": ["記錄可滾動檢視", "Scroll to see all records"],
  "设为锁屏": ["設為鎖定畫面", "Use as lock screen"],
  "设备响应无法解析，请检查文件是否已保存": ["裝置響應無法解析，請檢查檔案是否已儲存", "Invalid device response. Check whether the file was saved."],
  "设备响应无法解析，请重试": ["裝置響應無法解析，請重試", "Invalid device response. Try again."],
  "设备响应超时，请重试": ["裝置響應超時，請重試", "Device response timed out, please try again"],
  "设备正忙，请稍后重试": ["裝置正忙，請稍後重試", "Device busy. Try again later."],
  "请从设备显示的地址打开": ["請從裝置顯示的地址開啟", "Please open from the device's address"],
  "请从设备显示的地址打开管理页面": ["請從裝置顯示的地址開啟管理頁面", "Please open the management page from the device's displayed address"],
  "请先选择图片": ["請先選擇圖片", "Please select the picture first."],
  "请在设备热点页面配置网络": ["請在裝置熱點頁面配置網路", "Please configure the network on the device hotspot page"],
  "请插入 TF 卡后重试": ["請插入 TF 卡後重試", "Please insert a TF card and try again"],
  "路径过长，请缩短名称": ["路徑過長，請縮短名稱", "The path is too long. Please shorten the name"],
  "这个文件夹还是空的": ["這個資料夾還是空的", "This folder is still empty."],
  "连接不可用": ["連線不可用", "Connection not available"],
  "连接中断或接收超时，请重试": ["連線中斷或接收超時，請重試", "Connection interrupted or received timed out, please try again"],
  "连接中断，操作尚未发送": ["連線中斷，操作尚未傳送", "Connection interrupted, operation not yet sent"],
  "连接中断，文件尚未发送": ["連線中斷，檔案尚未傳送", "Connection interrupted, file not yet sent"],
  "连接中断，请保持连接设备所在网络，并确认墨水屏仍停留在传输页面。": ["連線中斷，請保持連線裝置所在網路，並確認墨水屏仍停留在傳輸頁面。", "Lost connection. Stay on the same network and keep the reader on its transfer screen."],
  "连接中断，请检查文件是否已保存后重试": ["連線中斷，請檢查檔案是否已儲存後重試", "Connection interrupted. Check if files have been saved and retryed"],
  "连接中断，请检查设备网络后重试": ["連線中斷，請檢查裝置網路後重試", "Connection interrupted. Please check the network and try again."],
  "选择 ": ["選擇 ", "Selection "],
  "选择上传文件": ["選擇上傳檔案", "Select Upload File"],
  "选择任意格式文件": ["選擇任意格式檔案", "Select any format file"],
  "选择图片": ["選擇圖片", "Select Picture"],
  "选择文件": ["選擇檔案", "Select File"],
  "选择本页可见文件": ["選擇本頁可見檔案", "Select a visible file for this page"],
  "选择锁屏图片": ["選擇鎖定畫面圖片", "Select Lockscreen Images"],
  "遗忘请求不应包含正文": ["遺忘請求不應包含正文", "The request to forget should not contain the text."],
  "重命名": ["重新命名", "Rename"],
  "重试": ["重試", "Retry"],
  "重试读取签名": ["重試讀取簽名", "Retry reading signature"],
  "锁屏壁纸": ["鎖定畫面桌布", "Lock screen wallpaper"],
  "锁屏壁纸设置不可用": ["鎖定畫面桌布設定不可用", "Wallpaper settings unavailable"],
  "锁屏裁剪": ["鎖定畫面裁剪", "Lock Screen Crop"],
  "页码无效": ["頁碼無效", "Invalid page number"],
  "（文件夹会删除其中所有文件）": ["（資料夾會刪除其中所有檔案）", "(folders remove all files)"],
  "，未发送": ["，未傳送", ", not sent"],
  "同名文件已存在，是否替换？\n": ["已有同名檔案，要取代嗎？\n", "A file with this name exists. Replace it?\n"],
  "系统日志": ["系統日誌", "System log"],
  "系统日志下载": ["系統日誌下載", "Download system log"],
  "系统日志状态": ["系統日誌狀態", "System log status"],
  "系统日志文件": ["系統日誌檔案", "System log files"],
  "导出本地诊断日志，帮助定位重启、刷屏与字体异常。": ["匯出本機診斷日誌，協助定位重啟、重新整理與字型異常。", "Export local diagnostic logs to diagnose reboots, refresh and font issues."],
  "记录异常重启、欠载降频、刷屏异常与字体切换失败等诊断信息，方便导出分析问题原因。": ["記錄異常重啟、欠載降頻、重新整理異常與字型切換失敗等診斷資訊，方便匯出分析問題原因。", "Captures unexpected reboots, clock fallbacks, display faults and font switch errors for offline analysis."],
  "下载系统日志": ["下載系統日誌", "Download system log"],
  "刷新状态": ["重新整理狀態", "Refresh status"],
  "正在读取系统日志状态…": ["正在讀取系統日誌狀態…", "Loading system log status…"],
  "正在读取状态…": ["正在讀取狀態…", "Loading status…"],
  "可在墨水屏「设置 → 电源管理 → 日志调试」中开启或清空系统日志。日志仅保存在本地 TF 卡，不会自动上传。": ["可在墨水屏「設定 → 電源管理 → 日誌除錯」中開啟或清空系統日誌。日誌僅儲存在本機 TF 卡，不會自動上傳。", "Enable or clear logging on the e-ink reader under Settings → Power → Log debug. Logs stay on the local TF card and are never uploaded automatically."],
  "日志记录已开启": ["日誌記錄已開啟", "System logging enabled"],
  "日志记录已关闭": ["日誌記錄已關閉", "System logging disabled"],
  "暂无系统日志文件": ["暫無系統日誌檔案", "No system log files found"],
  "未检测到 TF 卡": ["未偵測到 TF 卡", "No TF card detected"],
  "无法读取系统日志状态": ["無法讀取系統日誌狀態", "Could not read system log status"],
  "读取系统日志状态失败": ["讀取系統日誌狀態失敗", "Failed to read system log status"],
  "正在传输，请完成后再查看系统日志": ["正在傳輸，請完成後再檢視系統日誌", "Transfer in progress; try again once finished"],
  "正在传输，请完成后再下载系统日志": ["正在傳輸，請完成後再下載系統日誌", "Transfer in progress; try downloading once finished"],
  "开始下载 mogo-syslog.log": ["開始下載 mogo-syslog.log", "Downloading mogo-syslog.log"],
  "总大小 ": ["總大小 ", "Total "],
  " · 本次已写 ": [" · 本次已寫 ", " · Written "],
  " 行": [" 行", " lines"],
  " · 跳过 ": [" · 跳過 ", " · Skipped "],
  " · 错误 ": [" · 錯誤 ", " · Errors "],
  "当前无日志可下载；可先在墨水屏开启系统日志。": ["目前無日誌可下載；可先在墨水屏開啟系統日誌。", "No logs available yet; enable System log on the e-ink reader first."],
  "下载": ["下載", "Download"],
  "下载 ": ["下載 ", "Download "],
  "开始下载 ": ["開始下載 ", "Downloading "],
  "正在下载": ["正在下載", "Downloading"],
  "下载速率": ["下載速率", "Download speed"],
  "即将下载 · ": ["即將下載 · ", "Queued to download · "],
  "下载失败": ["下載失敗", "Download failed"],
  "已打包下载 ": ["已打包下載 ", "Downloaded ZIP with "],
  "保存压缩包": ["儲存壓縮檔", "Save ZIP"],
  "文件不存在": ["檔案不存在", "File not found"],
  "不支持下载文件夹": ["不支援下載資料夾", "Folders cannot be downloaded"],
  "无法读取文件": ["無法讀取檔案", "Could not read file"],
  "正在传输，请完成后再下载文件": ["正在傳輸，請完成後再下載檔案", "Transfer in progress; try downloading once finished"],
  "下载缓冲不可用": ["下載緩衝不可用", "Download buffer unavailable"],
  "请选择文件，暂不支持直接下载文件夹": ["請選擇檔案，暫不支援直接下載資料夾", "Select files to download; folders are not supported"],
  "（已忽略文件夹）": ["（已略過資料夾）", " (folders skipped)"],
  "所选文件总计超过 128 MB，请分批或逐个下载": ["所選檔案總計超過 128 MB，請分批或逐個下載", "Selected files exceed 128 MB; download individually or in smaller batches"],
  "下载长时间无响应，请重试": ["下載長時間無回應，請重試", "Download timed out; please retry"],
  "下载连接中断，请重试": ["下載連線中斷，請重試", "Download connection lost; please retry"],
  "划线笔记": ["劃線筆記", "Highlights"],
  "浏览、复制并下载你在墨水屏中收集的句子与注释。": ["瀏覽、複製並下載你在墨水屏中收集的句子與註釋。", "Browse, copy and download highlights and notes saved on your e-reader."],
  "刷新列表": ["重新整理列表", "Refresh"],
  "打包下载全部": ["打包下載全部", "Download all"],
  "正在读取划线笔记…": ["正在讀取劃線筆記…", "Loading highlights…"],
  "选择书籍预览划线": ["選擇書籍預覽劃線", "Select a book to preview"],
  "复制全文": ["複製全文", "Copy all"],
  "下载 TXT": ["下載 TXT", "Download TXT"],
  "暂无划线笔记，在墨水屏阅读正文长按即可划线收集句子。": ["暫無劃線筆記，在墨水屏閱讀正文長按即可劃線收集句子。", "No highlights yet. Long-press text while reading to highlight quotes."],
  "正在读取划线内容…": ["正在讀取劃線內容…", "Loading highlight text…"],
  "无法读取划线列表": ["無法讀取劃線列表", "Unable to load highlights list"],
  "无法读取划线内容": ["無法讀取劃線內容", "Unable to load highlight text"],
  "已复制全文到剪贴板": ["已複製全文到剪貼簿", "Copied text to clipboard"],
  "复制失败，请手动选中复制": ["複製失敗，請手動選取複製", "Copy failed; select text manually"],
  "开始下载全部划线笔记": ["開始下載全部劃線筆記", "Downloading all highlights"],
  "共 ": ["共 ", ""],
  " 本书有划线": [" 本書有劃線", " books with highlights"]
};
let webLocale='zh-CN';
function tr(key){return webLocale==='zh-CN'||!Object.hasOwn(webCopy,key)?key:webCopy[key][webLocale==='zh-TW'?0:1];}
const staticCopy=[];
if(document.createTreeWalker){
  const walker=document.createTreeWalker(document.body,NodeFilter.SHOW_TEXT);
  while(walker.nextNode()){
    const n=walker.currentNode,key=n.data.trim();
    if(n.parentElement?.closest('script,style') || !Object.hasOwn(webCopy,key))continue;
    const initial=n.data;staticCopy.push(()=>{n.data=initial.replace(key,()=>tr(key));});
  }
  for(const el of document.querySelectorAll('[title],[aria-label],[placeholder]'))
    for(const attr of ['title','aria-label','placeholder']){
      const key=el.getAttribute(attr);if(Object.hasOwn(webCopy,key))staticCopy.push(()=>el.setAttribute(attr,tr(key)));
    }
}
function setLocale(tag){
  const next=tag==='en'||tag==='zh-TW'?tag:'zh-CN';if(next===webLocale)return;
  webLocale=next;document.documentElement.lang=next;document.title=tr('mogo · WiFi 传书');
  staticCopy.forEach(apply=>apply());route();renderQueue();
}

const $ = id => document.getElementById(id);
const types = {
  file: {get title(){return tr('添加文件')}, get formats(){return tr('任意文件格式')}, accept:'', re:null, url:'/file-upload', limit:0},
  book: {get title(){return tr('添加书籍')}, formats:'EPUB / TXT / MOBI / AZW3', accept:'.epub,.txt,.mobi,.azw3', re:/\.(epub|txt|mobi|azw3)$/i, url:'/upload', limit:0},
  font: {get title(){return tr('添加字体')}, formats:'TTF / OTF', accept:'.ttf,.otf', re:/\.(ttf|otf)$/i, url:'/font-upload', limit:33554432},
  picture: {get title(){return tr('添加图片')}, formats:'JPG / JPEG / PNG', accept:'.jpg,.jpeg,.png', re:/\.(jpg|jpeg|png)$/i, url:'/image-upload', limit:20971520}
};
const fixedPaths = {book:'books', font:'fonts', picture:'pictures'};
const size = n => n >= 1073741824 ? (n/1073741824).toFixed(1)+' GB' : n >= 1048576 ? (n/1048576).toFixed(1)+' MB' : n >= 1024 ? Math.ceil(n/1024)+' KB' : n+' B';
const join = (dir, name) => dir ? dir+'/'+name : name;
const utf8 = new TextEncoder();
const nameBytes = name => utf8.encode(name).length;
const relativePathLimit = () => policy?.relative_path_limit ?? 238;
function uploadNameLimit(kind,destination) {
  if(kind==='file') return Math.max(0,relativePathLimit()-nameBytes(destination?destination+'/':''));
  return (kind==='book'?policy?.book_name_limit:policy?.media_name_limit) ?? 120;
}
function uploadNameBudget(name,kind,destination) {
  return nameBytes(name)+' / '+uploadNameLimit(kind,destination)+tr(' 个 UTF-8 字节（含扩展名）');
}
function uploadNameTooLong(name,kind,destination) {
  return nameBytes(name)>uploadNameLimit(kind,destination);
}
let policy=null, connected=false, busy=false, path='', page=0, pages=0, total=0;
let directoryItems=[], directoryLoading=false, directoryEpoch=0, directoryReady=false, descending=false;
let selected=new Set(), records=[], expandedQueue=false, editorAction=null, signatureLoaded=false;
let logsState=null, logsLoading=false;
let highlightsFiles=[], highlightsLoading=false, highlightsSdReady=true, highlightsActive=null, highlightsText='', highlightsEpoch=0;
let activeBatch=[], queueTimer=null;
const queueRows=new Map();
const cropWidth=684, cropHeight=1216;
let cropImage=null, cropZoom=1, cropX=0, cropY=0, cropPointer=null, cropEpoch=0;
function node(tag, className, text) {
  const el=document.createElement(tag);
  if(className) el.className=className;
  if(text!==undefined) el.textContent=text;
  return el;
}
function icon(name) {
  const svg=document.createElementNS('http://www.w3.org/2000/svg','svg');
  const use=document.createElementNS('http://www.w3.org/2000/svg','use');
  svg.setAttribute('aria-hidden','true'); use.setAttribute('href','#icon-'+name); svg.append(use); return svg;
}
function button(label, glyph, className='icon-button') {
  const el=node('button',className); el.type='button'; el.title=label; el.setAttribute('aria-label',label);
  el.append(icon(glyph)); return el;
}
function connection(ok) {
  connected=ok;
  $('connectionSignal').classList.toggle('online',ok);
  $('deviceSignal').classList.toggle('online',ok);
  $('connectionText').textContent=ok ? (policy.mode==='ap'?tr('热点连接'):tr('WiFi 连接')) : tr('连接不可用');
}
function disconnected() {
  connection(false);
  $('connectionError').textContent=tr('连接中断，请保持连接设备所在网络，并确认墨水屏仍停留在传输页面。');
  $('connectionError').hidden=false;
}
async function request(url, options={}) {
  const controller=new AbortController(), timer=setTimeout(()=>controller.abort(),15000);
  try {
    let response;
    try { response=await fetch(url,{cache:'no-store',...options,signal:controller.signal}); }
    catch(error) { disconnected(); throw Error(error.name==='AbortError'?tr('设备响应超时，请重试'):tr('连接中断，请检查设备网络后重试')); }
    let body;
    try { body=await response.json(); } catch { throw Error(tr('设备响应无法解析，请重试')); }
    if (body && typeof body.error==='string') body.error=tr(body.error);
    return {status:response.status,body};
  } finally { clearTimeout(timer); }
}
function uploadKind() { return {books:'book',fonts:'font',pictures:'picture'}[path] || 'file'; }
function selectedDownloadFiles() { return directoryItems.filter(item=>!item.directory && selected.has(item.name)); }
function syncControls() {
  document.querySelectorAll('button,input[type=file],input[type=range],input[type=checkbox]').forEach(el=>el.disabled=busy);
  const storageReady=!!policy && !policy.is_flash && connected;
  const browsing=busy || directoryLoading || !storageReady;
  for(const id of ['newFolder','selectAll','deleteSelected','sort','search']) $(id).disabled=browsing;
  $('downloadSelected').disabled=browsing || !selectedDownloadFiles().length;
  $('search').disabled=$('sort').disabled=directoryLoading || !directoryReady;
  $('expandQueue').disabled=false;
  $('queueFollow').disabled=!records.some(entry=>entry.status==='uploading');
  $('chooseFiles').disabled=$('filePicker').disabled=$('mobile-upload').disabled=busy || !storageReady;
  $('chooseAnyFile').disabled=$('genericPicker').disabled=busy || !storageReady;
  $('chooseAnyFile').hidden=uploadKind()==='file';
  $('chooseWallpaper').disabled=$('wallpaperFile').disabled=busy || !storageReady;
  $('wallpaperSend').disabled=busy || !storageReady || !cropImage;
  $('cropZoom').disabled=$('cropReset').disabled=busy || !cropImage;
  $('up').disabled=busy || directoryLoading || !storageReady || !path;
  $('previous').disabled=busy || directoryLoading || !storageReady || page<=0;
  $('next').disabled=busy || directoryLoading || !storageReady || page+1>=pages;
  $('signatureText').disabled=$('signatureSave').disabled=busy || !signatureLoaded;
  $('logsRefresh').disabled=busy || logsLoading || !connected;
  $('logsDownload').disabled=busy || logsLoading || !connected || !logsState || !logsState.available;
  $('highlightsRefresh').disabled=busy || highlightsLoading || !connected;
  $('highlightsDownloadAll').disabled=busy || highlightsLoading || !connected || !highlightsSdReady || !highlightsFiles.length;
  $('highlightsCopy').disabled=busy || !highlightsText;
  $('highlightsDownload').disabled=busy || !connected || !highlightsActive;
  $('clearQueue').disabled=busy || !records.some(item=>item.status!=='uploading' && item.status!=='waiting');
  document.querySelectorAll('[data-file-action]').forEach(el=>el.disabled=browsing);
}
function lock(value) {
  busy=value; cropPointer=null; $('rowMenu').hidden=true;
  if(!value && queueTimer!==null) { clearInterval(queueTimer); queueTimer=null; }
  syncControls(); updateTransferStatus();
}
async function info() {
  const r=await request('/info');
  if(r.status!==200) throw Error(tr(r.body.error)||tr('无法读取存储状态'));
  policy=r.body; setLocale(policy.locale); connection(true); $('connectionError').hidden=false;
  $('connectionError').textContent=policy.is_flash?tr('未检测到 TF 卡，请插卡后重新进入传输页面'):'';
  $('connectionError').hidden=!policy.is_flash;
  $('storage').textContent=policy.is_flash?tr('TF 卡未就绪'):tr('TF 卡已就绪 · 剩余 ')+size(policy.free_bytes);
  $('mobileStorage').textContent=policy.is_flash?tr('TF 卡未就绪'):tr('TF 卡剩余 ')+size(policy.free_bytes);
  $('deviceAddress').textContent=location.host;
  updateUpload(); syncControls();
}
function updateUpload() {
  const kind=uploadKind(), config=types[kind];
  $('uploadTitle').textContent=config.title; $('uploadFormats').textContent=config.formats;
  $('filePicker').accept=config.accept; $('uploadDestination').textContent=tr('保存到 /')+path;
  const limit=config.limit || (kind==='book' && policy && policy.file_limit);
  $('uploadLimit').textContent=(limit?tr('单文件不超过 ')+size(limit)+'。':'')+tr('文件名最多 ')+uploadNameLimit(kind,path)+tr(' 个 UTF-8 字节（含扩展名）。同名文件上传前确认。');
  document.querySelectorAll('[data-folder]').forEach(el=>el.setAttribute('aria-pressed',String(el.dataset.folder===path)));
}
function filteredItems() {
  const text=$('search').value.trim().toLocaleLowerCase();
  return directoryItems.filter(item=>item.name.toLocaleLowerCase().includes(text)).sort((a,b)=>Number(b.directory)-Number(a.directory) || a.name.localeCompare(b.name,webLocale)*(descending?-1:1));
}
function renderDirectory() {
  const items=filteredItems(); $('entries').replaceChildren();
  for(const item of items) {
    const row=node('li','file-row'), identity=node('div','file-identity');
    const check=node('input'); check.type='checkbox'; check.checked=selected.has(item.name);
    check.setAttribute('aria-label',tr('选择 ')+item.name); check.setAttribute('data-file-action','');
    check.onchange=()=>{ check.checked?selected.add(item.name):selected.delete(item.name); renderDirectory(); };
    const extension=item.directory?tr('文件夹'):item.name.includes('.')?item.name.split('.').pop().toUpperCase():tr('文件');
    const glyph=item.directory?'folder':/\.(png|jpe?g)$/i.test(item.name)?'image':/\.(ttf|otf)$/i.test(item.name)?'type':'file-text';
    const name=node(item.directory?'button':'div','filename',item.name); name.title=item.name;
    name.append(node('small','filename-detail',extension));
    if(item.directory) { name.type='button'; name.setAttribute('data-file-action',''); name.onclick=()=>navigate(join(path,item.name)); }
    identity.append(check,icon(glyph),name);
    const actions=node('div','row-actions');
    if(!item.directory) {
      const dl=button(tr('下载 ')+item.name,'download'); dl.setAttribute('data-file-action','');
      dl.onclick=()=>downloadFile(item);
      actions.append(dl);
    }
    const more=button(item.name+tr(' 的更多操作'),'ellipsis'); more.setAttribute('data-file-action','');
    more.onclick=event=>{ if(event) event.stopPropagation(); openMenu(more,item); };
    actions.append(more);
    row.classList.toggle('selected',selected.has(item.name));
    row.append(identity,node('span','file-size number',item.directory?'-':size(item.size)),node('span','file-kind',extension),actions);
    $('entries').append(row);
  }
  $('selectionBar').hidden=!selected.size; $('selectionCount').textContent=tr('已选 ')+selected.size+tr(' 项');
  $('selectAll').checked=items.length>0 && items.every(item=>selected.has(item.name));
  $('selectAll').indeterminate=selected.size>0 && !$('selectAll').checked;
  if(directoryReady) $('listState').textContent=items.length?'':directoryItems.length?tr('本页没有匹配的文件'):tr('这个文件夹还是空的');
  $('fileTotal').textContent=directoryReady?(($('search').value?tr('本页匹配 ')+items.length+tr(' 项 · '):'')+tr('共 ')+total+tr(' 项')):'';
  $('pageState').textContent=(pages?page+1:0)+' / '+pages;
  syncControls();
}
async function loadDirectory() {
  const epoch=++directoryEpoch, requestedPath=path, requestedPage=page;
  directoryLoading=true; directoryReady=false; selected.clear(); directoryItems=[]; pages=0; total=0;
  $('rowMenu').hidden=true; $('retryDirectory').hidden=true;
  $('path').textContent='/'+path; $('directoryCount').textContent=tr('正在读取目录…');
  $('listState').textContent=tr('正在读取目录…'); renderDirectory(); updateUpload();
  try {
    if(!policy || policy.is_flash) { $('listState').textContent=tr('TF 卡未就绪'); $('directoryCount').textContent=''; return; }
    const r=await request('/files?'+(requestedPath?'path='+encodeURIComponent(requestedPath)+'&':'')+'page='+requestedPage);
    if(epoch!==directoryEpoch) return;
    if(r.status!==200) throw Error(tr(r.body.error)||tr('目录读取失败'));
    pages=r.body.pages; total=r.body.total;
    if(page>=pages && page) { page=0; return loadDirectory(); }
    directoryItems=r.body.items; directoryReady=true;
    $('directoryCount').textContent=total+tr(' 项 · 每页最多 20 项');
    renderDirectory();
  } catch(error) { if(epoch===directoryEpoch) { showError(error); $('directoryCount').textContent=tr('目录读取失败'); $('retryDirectory').hidden=false; } }
  finally { if(epoch===directoryEpoch) { directoryLoading=false; syncControls(); } }
}
function showError(error) { $('listState').textContent=error.message||String(error); }
function navigate(destination) {
  if(busy) return;
  path=destination; page=0; $('search').value=''; return loadDirectory();
}
async function refresh() {
  if(busy) return;
  try { await info(); await loadDirectory(); }
  catch(error) { $('storage').textContent=error.message; showError(error); $('retryDirectory').hidden=false; }
  finally { syncControls(); }
}
function fileDownloadUrl(relativePath) {
  return '/files/download?path='+encodeURIComponent(relativePath);
}
function triggerDownload(url,filename) {
  const link=document.createElement('a');
  link.href=url; link.download=filename;
  document.body?.append?.(link); link.click(); link.remove?.();
}
function downloadFile(item) {
  if(busy || directoryLoading || !item || item.directory || !connected || !policy || policy.is_flash) return;
  triggerDownload(fileDownloadUrl(join(path,item.name)),item.name);
  $('listState').textContent=tr('开始下载 ')+item.name;
}
const crcTable=(()=>{const t=new Uint32Array(256);for(let i=0;i<256;++i){let c=i;for(let k=0;k<8;++k)c=(c&1)?(0xedb88320^(c>>>1)):(c>>>1);t[i]=c>>>0;}return t;})();
function crc32(bytes) {
  let c=0xffffffff;
  for(let i=0;i<bytes.length;++i) c=crcTable[(c^bytes[i])&0xff]^(c>>>8);
  return (c^0xffffffff)>>>0;
}
// 仅打包 STORE（无压缩）ZIP 并设 UTF-8 标志位，零依赖兼容桌面与手机解压。
// Build an uncompressed STORE ZIP with the UTF-8 flag set for zero-dependency desktop/mobile extraction.
function buildStoreZip(entries) {
  const now=new Date();
  const dosTime=((now.getHours()<<11)|(now.getMinutes()<<5)|(now.getSeconds()>>1))&0xffff;
  const dosDate=(((Math.max(1980,now.getFullYear())-1980)<<9)|((now.getMonth()+1)<<5)|now.getDate())&0xffff;
  const parts=[], central=[];
  let offset=0;
  for(const item of entries) {
    const name=utf8.encode(item.name), data=item.data, crc=crc32(data), len=data.length;
    const local=new Uint8Array(30+name.length), lv=new DataView(local.buffer);
    lv.setUint32(0,0x04034b50,true); lv.setUint16(4,20,true); lv.setUint16(6,0x0800,true);
    lv.setUint16(8,0,true); lv.setUint16(10,dosTime,true); lv.setUint16(12,dosDate,true);
    lv.setUint32(14,crc,true); lv.setUint32(18,len,true); lv.setUint32(22,len,true);
    lv.setUint16(26,name.length,true); local.set(name,30);
    parts.push(local,data);
    const cd=new Uint8Array(46+name.length), cv=new DataView(cd.buffer);
    cv.setUint32(0,0x02014b50,true); cv.setUint16(4,20,true); cv.setUint16(6,20,true);
    cv.setUint16(8,0x0800,true); cv.setUint16(10,0,true); cv.setUint16(12,dosTime,true);
    cv.setUint16(14,dosDate,true); cv.setUint32(16,crc,true); cv.setUint32(20,len,true);
    cv.setUint32(24,len,true); cv.setUint16(28,name.length,true); cv.setUint32(42,offset,true);
    cd.set(name,46); central.push(cd);
    offset+=local.length+len;
  }
  const cdSize=central.reduce((sum,buf)=>sum+buf.length,0);
  const eocd=new Uint8Array(22), ev=new DataView(eocd.buffer);
  ev.setUint32(0,0x06054b50,true); ev.setUint16(8,entries.length,true);
  ev.setUint16(10,entries.length,true); ev.setUint32(12,cdSize,true); ev.setUint32(16,offset,true);
  parts.push(...central,eocd);
  return new Blob(parts,{type:'application/zip'});
}
async function fetchDownloadBytes(url,expectedSize,onProgress) {
  const controller=new AbortController(); let timer, stalled=false;
  const arm=()=>{ clearTimeout(timer); timer=setTimeout(()=>{ stalled=true; controller.abort(); },30000); };
  arm();
  try {
    let response;
    try { response=await fetch(url,{cache:'no-store',signal:controller.signal}); }
    catch(error) { disconnected(); throw Error(stalled?tr('下载长时间无响应，请重试'):tr('下载连接中断，请重试')); }
    if(!response.ok) {
      let message=tr('下载失败');
      try { const body=await response.json(); if(body && typeof body.error==='string') message=tr(body.error); } catch {}
      throw Error(message);
    }
    const headerSize=Number(response.headers?.get?.('X-File-Size')||0);
    const total=headerSize>0?headerSize:expectedSize;
    if(response.body && typeof response.body.getReader==='function') {
      const reader=response.body.getReader(), chunks=[];
      let loaded=0;
      for(;;) {
        arm();
        let next;
        try { next=await reader.read(); }
        catch { disconnected(); throw Error(stalled?tr('下载长时间无响应，请重试'):tr('下载连接中断，请重试')); }
        if(next.done) break;
        const chunk=next.value instanceof Uint8Array?next.value:new Uint8Array(next.value);
        chunks.push(chunk); loaded+=chunk.length;
        onProgress(loaded,total||loaded);
      }
      const merged=new Uint8Array(loaded);
      let pos=0;
      for(const chunk of chunks) { merged.set(chunk,pos); pos+=chunk.length; }
      return merged;
    }
    arm();
    const bytes=new Uint8Array(await response.arrayBuffer());
    onProgress(bytes.length,total||bytes.length);
    return bytes;
  } finally { clearTimeout(timer); }
}
function openMenu(anchor,item) {
  if(busy || directoryLoading) return;
  const menu=$('rowMenu'); menu.replaceChildren();
  const actions=item.directory
    ? [['rename',tr('重命名'),'pencil'],['copy',tr('复制'),'copy'],['delete',tr('删除'),'trash2']]
    : [['download',tr('下载'),'download'],['rename',tr('重命名'),'pencil'],['copy',tr('复制'),'copy'],['delete',tr('删除'),'trash2']];
  for(const [action,label,glyph] of actions) {
    const el=button(label,glyph,action==='delete'?'danger':''); el.append(node('span','',label));
    el.onclick=()=>{ menu.hidden=true; if(action==='download') downloadFile(item); else openEditor(action,item); }; menu.append(el);
  }
  const rect=anchor.getBoundingClientRect(); menu.hidden=false;
  menu.style.left=Math.max(8,Math.min(innerWidth-158,rect.right-150))+'px';
  menu.style.top=Math.max(8,Math.min(innerHeight-(item.directory?144:182),rect.bottom+4))+'px';
  menu.firstElementChild.focus();
}
function openEditor(action,item) {
  if(busy || !policy || policy.is_flash) return;
  const bulk=action==='bulk-delete', deleting=action==='delete'||bulk;
  const items=bulk?directoryItems.filter(entry=>selected.has(entry.name)):[item];
  editorAction={action,source:item?join(path,item.name):path,dir:path,item,items};
  $('editorTitle').textContent={rename:tr('重命名'),copy:tr('复制'),delete:tr('删除'),mkdir:tr('新建文件夹'),'bulk-delete':tr('删除所选文件')}[action];
  $('editorDescription').textContent=deleting?(bulk?tr('所选 ')+items.length+tr(' 项'):join(path,item.name))+tr('（文件夹会删除其中所有文件）'):tr('位置：/')+path;
  $('editorError').textContent=''; $('editorNameBudget').hidden=true;
  $('editorLabel').textContent=tr('名称'); $('editorName').hidden=$('editorLabel').hidden=deleting;
  $('editorName').value=action==='copy'?(item.directory?item.name+tr(' 副本'):item.name.replace(/(\.[^.]+)?$/,tr(' 副本$1'))):item?item.name:'';
  $('editorConfirm').textContent=deleting?tr('确认删除'):tr('保存');
  $('editor').showModal(); if(!deleting) $('editorName').focus();
}
function openUploadNameEditor(entry) {
  if(busy || entry.status!=='error' || !entry.file) return;
  const dot=entry.name.lastIndexOf('.');
  const extension=dot>0?entry.name.slice(dot):'';
  editorAction={action:'upload-name',entry,extension};
  $('editorTitle').textContent=tr('修改保存名称');
  $('editorDescription').textContent=tr('仅修改设备 /')+entry.destination+tr(' 中的保存名称，不会更改本地文件。');
  $('editorLabel').textContent=extension?tr('文件名（扩展名 ')+extension+tr(' 不变）'):tr('文件名');
  $('editorName').hidden=$('editorLabel').hidden=false;
  $('editorName').value=extension?entry.name.slice(0,dot):entry.name;
  $('editorConfirm').textContent=tr('保存并重试');
  $('editorNameBudget').hidden=false;
  updateEditorNameBudget();
  $('editor').showModal(); $('editorName').focus();
}
function updateEditorNameBudget() {
  if(editorAction?.action!=='upload-name') return;
  const {entry,extension}=editorAction;
  $('editorNameBudget').textContent=uploadNameBudget($('editorName').value+extension,entry.kind,entry.destination);
  $('editorError').textContent='';
}
function uploadNameIsValid(name,kind) {
  if(!name || /[\x00-\x1f\x7f\\/:*?"<>|]/.test(name) || name.startsWith(' ') || name.endsWith(' ')) return false;
  if(kind==='file') return !name.endsWith('.');
  return !name.startsWith('.') && !name.includes('..') && types[kind].re.test(name);
}
async function submitEditor() {
  if(busy || !editorAction) return;
  const {action,source,dir,items}=editorAction, deleting=action==='delete'||action==='bulk-delete';
  if(action==='upload-name') {
    const {entry,extension}=editorAction, stem=$('editorName').value, name=stem+extension;
    updateEditorNameBudget();
    if(!stem || !uploadNameIsValid(name,entry.kind)) { $('editorError').textContent=tr('名称无效，请检查空格、斜杠或特殊符号'); return; }
    if(uploadNameTooLong(name,entry.kind,entry.destination)) { $('editorError').textContent=tr('文件名仍然过长，请再缩短一些'); return; }
    entry.name=name;
    $('editor').close(); editorAction=null;
    return sendFiles([entry.file],entry.kind,entry.destination,entry);
  }
  const name=$('editorName').value.trim(), target=join(dir,name);
  if(!deleting && (!name || name==='.' || name==='..' || /[\\/:*?"<>|]/.test(name))) { $('editorError').textContent=tr('名称不能包含斜杠或特殊符号'); return; }
  if(!deleting && nameBytes(target)>relativePathLimit()) { $('editorError').textContent=tr('路径过长，请缩短名称'); return; }
  lock(true);
  try {
    try { await info(); if(policy.is_flash) throw Error(tr('TF 卡未就绪')); }
    catch(error) { $('editorError').textContent=error.message; return; }
    const operations=deleting?items.map(item=>({action:'delete',path:join(dir,item.name)})):[{action,path:source,target}];
    const failed=[], retryItems=[];
    for(const payload of operations) {
      try { if(!connected) throw Error(tr('连接中断，操作尚未发送')); const r=await request('/files',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(payload)}); if(r.status!==200) throw Error(tr(r.body.error)||tr('操作失败')); selected.delete(payload.path.slice(dir.length+(dir?1:0))); }
      catch(error) { failed.push(payload.path+'：'+error.message); if(deleting) retryItems.push(items.find(item=>join(dir,item.name)===payload.path)); }
    }
    if(failed.length) { $('editorError').textContent=failed.join('；'); if(deleting) editorAction.items=retryItems; }
    else $('editor').close();
    try { await info(); await loadDirectory(); } catch(error) { showError(error); }
  } finally { lock(false); }
}
function revokeRecordUrls(list) {
  for(const item of list) if(item.downloadUrl) { URL.revokeObjectURL(item.downloadUrl); item.downloadUrl=null; }
}
function trimRecords() {
  if(records.length<=40) return;
  revokeRecordUrls(records.slice(0,records.length-40));
  records=records.slice(-40);
}
function createRecord(file,kind,destination,direction='upload') {
  const record={file:direction==='upload'?file:null,name:file.name,size:file.size,kind,destination,direction,status:'waiting',progress:0,loaded:0,samples:[],message:'',nameTooLong:false,downloadUrl:null,downloadName:''};
  records.push(record); return record;
}
function beginTransfer(entry) {
  entry.loaded=0; entry.progress=0; entry.samples=[{time:performance.now(),bytes:0}];
  if(queueTimer===null) queueTimer=setInterval(updateTransferStatus,1000);
}
function transferSpeed(entry,now=performance.now()) {
  const samples=entry.samples;
  if(!samples.length || now-samples[samples.length-1].time>=3000) return 0;
  while(samples.length>1 && samples[1].time<=now-3000) samples.shift();
  const elapsed=now-samples[0].time;
  return elapsed>=100?Math.max(0,(entry.loaded-samples[0].bytes)*1000/elapsed):0;
}
function updateTransferProgress(entry,done,length) {
  entry.loaded=Math.min(Math.max(entry.size,done),Math.max(0,done));
  entry.progress=length?Math.min(100,Math.floor(done/length*100)):0;
  const now=performance.now();
  entry.samples.push({time:now,bytes:entry.loaded});
  while(entry.samples.length>64) entry.samples.shift();
  const row=queueRows.get(entry);
  if(row) {
    row.label.textContent=entry.direction!=='download' && entry.progress>=100?tr('等待确认'):entry.progress+'%';
    row.bytes.textContent=size(entry.loaded)+' / '+size(entry.size);
    row.fill.style.width=entry.progress+'%';
  }
  updateTransferStatus();
}
function updateTransferStatus() {
  const current=activeBatch.find(entry=>entry.status==='uploading');
  const waiting=activeBatch.filter(entry=>entry.status==='waiting').length;
  const done=activeBatch.filter(entry=>entry.status==='complete').length;
  const failed=activeBatch.filter(entry=>entry.status==='error').length;
  const skipped=activeBatch.filter(entry=>entry.status==='skipped').length;
  const processed=done+failed+skipped;
  const focus=current || (busy?activeBatch.find(entry=>entry.status==='waiting'):null);
  const isDownload=activeBatch.some(entry=>entry.direction==='download');
  const percent=activeBatch.length?Math.min(100,Math.floor((processed+(current?Math.min(.99,current.progress/100):0))*100/activeBatch.length)):0;
  $('queueCurrent').classList.toggle('idle',!busy);
  $('queueSpeedLabel').textContent=isDownload?tr('下载速率'):tr('上传速率');
  $('queueState').textContent=current?(current.direction==='download'?tr('正在下载'):current.progress>=100?tr('等待设备确认'):tr('正在上传')):focus?tr('准备传输'):failed?tr('传输结束 · 有未完成项'):skipped?tr('传输结束'):activeBatch.length?tr('本批完成'):tr('暂无传输');
  $('queuePosition').textContent=focus?tr('第 ')+(activeBatch.indexOf(focus)+1)+' / '+activeBatch.length+tr(' 项'):'';
  $('queueCurrentName').textContent=focus?focus.name:activeBatch.length?activeBatch.length+tr(' 个文件已处理'):tr('暂无传输记录');
  $('queueCurrentDetail').textContent=current?size(current.loaded)+' / '+size(current.size)+(current.direction!=='download' && current.progress>=100?tr(' · 等待写入结果'):' · '+current.progress+'%'):focus?(focus.direction==='download'?tr('即将下载 · '):tr('即将发送 · '))+size(focus.size):'';
  const speed=current && (current.direction==='download' || current.progress<100)?transferSpeed(current):0;
  $('queueSpeed').textContent=current && (current.direction==='download' || current.progress<100)?(speed>0?size(speed)+'/s':current.loaded?'0 B/s':tr('计算中…')):'—';
  $('queueProcessed').textContent=tr('已处理 ')+processed+' / '+activeBatch.length+tr(' 项');
  $('queueProgressFill').style.width=percent+'%';
  $('queueProgress').setAttribute('aria-valuenow',String(percent));
  $('queueProgress').setAttribute('aria-valuetext',tr('本批已处理 ')+processed+' / '+activeBatch.length+tr(' 项'));
  const summary=activeBatch.length?tr('已完成 ')+done+tr(' · 等待 ')+waiting+(failed?tr(' · 未完成 ')+failed:'')+(skipped?tr(' · 跳过 ')+skipped:''):tr('暂无传输记录');
  if($('queueSummary').textContent!==summary) $('queueSummary').textContent=summary;
  $('queueFollow').hidden=!current; $('queueFollow').disabled=!current;
}
function renderQueue() {
  const scrollTop=$('queueList').scrollTop;
  $('queueList').replaceChildren(); queueRows.clear();
  for(const [index,entry] of records.entries()) {
    const row=node('li','queue-item'), identity=node('div','queue-identity');
    const name=node('span','',entry.name); name.title=entry.name;
    row.classList.toggle('current',entry.status==='uploading');
    if(entry.status==='uploading') row.setAttribute('aria-current','true');
    identity.append(node('small','queue-order',String(index+1)),icon(entry.direction==='download'?'download':entry.kind==='font'?'type':'file-text'),name);
    const detail=node('div','queue-info'), status=node('span','queue-status '+entry.status);
    const label=node('span','',{waiting:tr('等待中'),uploading:entry.direction!=='download' && entry.progress>=100?tr('等待确认'):entry.progress+'%',complete:tr('已完成'),error:tr('未完成'),skipped:tr('已跳过')}[entry.status]);
    const bytes=node('span','',entry.status==='uploading'?size(entry.loaded)+' / '+size(entry.size):size(entry.size));
    if(entry.status==='complete') status.append(icon('check'));
    status.append(label); detail.append(bytes,status);
    row.append(identity,detail);
    const fill=node('span');
    if(entry.status==='uploading') { const bar=node('div','queue-progress'); fill.style.width=entry.progress+'%'; bar.append(fill); row.append(bar); }
    queueRows.set(entry,{row,label,bytes,fill});
    if(entry.message) row.append(node('p','queue-error',entry.message));
    if(entry.status==='complete' && entry.downloadUrl) {
      const save=node('a','text-button'); save.href=entry.downloadUrl; save.download=entry.downloadName||'mogo-files.zip';
      save.append(icon('download'),node('span','',tr('保存压缩包')));
      row.append(save);
    }
    if(entry.status==='error' && entry.file) {
      const label=entry.nameTooLong?tr('修改保存名称'):tr('重试');
      const retry=button(label+' '+entry.name,entry.nameTooLong?'pencil':'refresh-cw','text-button');
      retry.append(node('span','',label));
      retry.onclick=()=>entry.nameTooLong?openUploadNameEditor(entry):sendFiles([entry.file],entry.kind,entry.destination,entry);
      row.append(retry);
    }
    $('queueList').append(row);
  }
  $('queueList').scrollTop=scrollTop;
  $('transferQueue').hidden=!records.length;
  $('files-view').classList.toggle('has-transfers',records.length>0);
  $('queueCount').textContent=records.length||'';
  $('queueListLabel').textContent=tr('全部 ')+records.length+tr(' 项 · 按选择顺序');
  $('queueList').classList.toggle('expanded',expandedQueue);
  $('expandQueue').hidden=records.length<=4; $('expandQueue').textContent=expandedQueue?tr('收起列表'):tr('展开列表');
  $('expandQueue').setAttribute('aria-expanded',String(expandedQueue));
  syncControls(); updateTransferStatus();
}
function upload(file,url,onProgress) {
  return new Promise((resolve,reject)=>{
    const xhr=new XMLHttpRequest(); let timer, stalled=false;
    const arm=()=>{ clearTimeout(timer); timer=setTimeout(()=>{ stalled=true; xhr.abort(); },120000); };
    const failure=()=>{ clearTimeout(timer); disconnected(); reject(Error(stalled?tr('传输长时间无响应，请检查设备文件后重试'):tr('连接中断，请检查文件是否已保存后重试'))); };
    xhr.open('PUT',url);
    xhr.upload.onprogress=event=>{ arm(); onProgress(event.loaded,event.total||file.size); };
    xhr.onload=()=>{ clearTimeout(timer); try { resolve({status:xhr.status,body:JSON.parse(xhr.responseText)}); } catch { reject(Error(tr('设备响应无法解析，请检查文件是否已保存'))); } };
    xhr.onerror=xhr.onabort=failure; arm(); try { xhr.send(file); } catch(error) { clearTimeout(timer); reject(error); }
  });
}
async function downloadSelectedFiles() {
  if(busy || directoryLoading || !connected || !policy || policy.is_flash) return;
  const files=selectedDownloadFiles(), skippedDirs=selected.size-files.length;
  if(!files.length) { $('listState').textContent=tr('请选择文件，暂不支持直接下载文件夹'); return; }
  if(files.length===1) {
    downloadFile(files[0]);
    if(skippedDirs>0) $('listState').textContent=tr('开始下载 ')+files[0].name+tr('（已忽略文件夹）');
    return;
  }
  const totalBytes=files.reduce((sum,item)=>sum+(item.size||0),0);
  if(totalBytes>134217728) { $('listState').textContent=tr('所选文件总计超过 128 MB，请分批或逐个下载'); return; }
  trimRecords();
  const dir=path, batch=files.map(item=>createRecord({name:item.name,size:item.size||0},'file',dir,'download'));
  activeBatch=batch;
  lock(true); renderQueue();
  const archive=[]; let failed=0;
  try {
    for(let i=0;i<batch.length;++i) {
      const entry=batch[i], item=files[i];
      entry.status='uploading'; entry.message=''; beginTransfer(entry); renderQueue();
      try {
        if(!connected) throw Error(tr('下载连接中断，请重试'));
        const bytes=await fetchDownloadBytes(fileDownloadUrl(join(dir,item.name)),item.size||0,(done,length)=>updateTransferProgress(entry,done,length));
        entry.status='complete'; entry.loaded=bytes.length; entry.size=bytes.length; entry.progress=100;
        archive.push({name:item.name,data:bytes});
      } catch(error) { entry.status='error'; entry.message=error.message; ++failed; }
      finally { renderQueue(); }
    }
    if(archive.length) {
      const folderName=(dir?dir.split('/').pop():'mogo-files').replace(/[\\/:*?"<>|]/g,'_')||'mogo-files';
      const zipName=folderName+'.zip';
      const blob=buildStoreZip(archive), url=URL.createObjectURL(blob);
      const lastDone=[...batch].reverse().find(entry=>entry.status==='complete');
      if(lastDone) { lastDone.downloadUrl=url; lastDone.downloadName=zipName; }
      triggerDownload(url,zipName);
      $('listState').textContent=tr('已打包下载 ')+zipName+(skippedDirs>0?tr('（已忽略文件夹）'):'')+(failed?' · '+failed+tr(' 个未完成'):'');
    } else if(failed) {
      $('listState').textContent=tr('下载失败');
    }
  } finally { renderQueue(); lock(false); }
}
async function sendFiles(files,kind=uploadKind(),destination=path,retry=null) {
  if(busy || !files.length) return;
  if(!retry) trimRecords();
  if(kind!=='file') destination=fixedPaths[kind];
  const config=types[kind], batch=retry?[retry]:files.map(file=>createRecord(file,kind,destination));
  activeBatch=batch;
  if(retry) { retry.status='waiting'; retry.message=''; retry.nameTooLong=false; }
  lock(true); renderQueue();
  let saved=0,failed=0,skipped=0;
  try {
    try { await info(); if(policy.is_flash) throw Error(tr('TF 卡未就绪')); }
    catch(error) { for(const entry of batch) { entry.status='error'; entry.message=error.message; } $('uploadResult').textContent=error.message; return; }
    for(const entry of batch) {
      if(!records.includes(entry)) records.push(entry);
      if(uploadNameTooLong(entry.name,kind,destination)) {
        entry.status='error'; entry.nameTooLong=true;
        entry.message=tr('文件名过长：')+uploadNameBudget(entry.name,kind,destination)+tr('，未发送');
        ++failed;
      }
    }
    renderQueue();
    // 目标和 File 在本批次内固定；刷新失败不改变已确认的上传结果。
    // Freeze each batch's target and File; refresh failures cannot undo acknowledged uploads.
    for(const entry of batch) {
      if(entry.nameTooLong) continue;
      entry.status='uploading'; entry.message=''; beginTransfer(entry); renderQueue();
      const file=entry.file;
      try {
        if(!connected) throw Error(tr('连接中断，文件尚未发送'));
        if(config.re && (!config.re.test(entry.name)||entry.name.startsWith('.'))) throw Error(tr('文件格式不支持'));
        if(kind!=='file' && !file.size) throw Error(tr('文件为空'));
        if((config.limit && file.size>config.limit)||(kind==='book' && policy.file_limit && file.size>policy.file_limit)) throw Error(tr('文件超过上限'));
        if(file.size>policy.free_bytes) throw Error(tr('TF 卡剩余空间不足'));
        const target=join(destination,entry.name);
        const url=config.url+(kind==='file'?'?path='+encodeURIComponent(target):'?name='+encodeURIComponent(entry.name));
        const progress=(done,length)=>updateTransferProgress(entry,done,length);
        let response=await upload(file,url,progress);
        if(response.status===409) {
          if(!confirm(tr('同名文件已存在，是否替换？\n')+target)) { entry.status='skipped'; entry.file=null; ++skipped; continue; }
          beginTransfer(entry); updateTransferProgress(entry,0,file.size);
          response=await upload(file,url+'&overwrite=1',progress);
        }
        if(response.status!==200) throw Error(tr(response.body.error)||tr('上传失败'));
        entry.status='complete'; entry.file=null; entry.progress=100; ++saved;
        try { await info(); if(path===(kind==='file'?destination:fixedPaths[kind])) await loadDirectory(); }
        catch(error) { showError(Error(tr('文件已保存，状态更新失败：')+error.message)); }
      } catch(error) { entry.status='error'; entry.message=error.message; ++failed; }
      finally { renderQueue(); }
    }
    $('uploadResult').textContent=tr('已保存 ')+saved+tr(' 个文件到 /')+(kind==='file'?destination:fixedPaths[kind])+(skipped?' · '+skipped+tr(' 个已跳过'):'')+(failed?' · '+failed+tr(' 个未完成'):'');
  } finally { renderQueue(); lock(false); }
}
async function loadSignature() {
  if(busy) return;
  $('signatureResult').textContent=tr('正在读取签名…'); $('signatureRetry').hidden=true;
  try {
    const r=await request('/signature'); if(r.status!==200) throw Error(tr(r.body.error)||tr('无法读取签名'));
    $('signatureText').value=r.body.signature||''; $('signaturePreview').textContent=$('signatureText').value;
    signatureLoaded=true; $('signatureResult').textContent='';
  } catch(error) { $('signatureResult').textContent=error.message; $('signatureRetry').hidden=false; }
  finally { syncControls(); }
}
async function saveSignature() {
  if(busy || !signatureLoaded) return;
  const text=$('signatureText').value;
  if(new TextEncoder().encode(text).length>63) { $('signatureResult').textContent=tr('签名过长，最多63字节（约21个汉字）'); return; }
  if(/[\x00-\x1f\x7f\u2028\u2029]/.test(text)) { $('signatureResult').textContent=tr('签名不能包含换行或控制字符'); return; }
  lock(true);
  try {
    $('signatureResult').textContent=tr('正在保存…');
    const r=await request('/signature',{method:'POST',headers:{'Content-Type':'text/plain; charset=utf-8'},body:text});
    if(r.status!==200) throw Error(tr(r.body.error)||tr('保存失败'));
    $('signatureResult').textContent=text?tr('签名已保存，mogo 状态栏已更新'):tr('签名已清除');
  } catch(error) { $('signatureResult').textContent=error.message; }
  finally { lock(false); }
}
function cropScale() { return cropImage?Math.max(cropWidth/cropImage.naturalWidth,cropHeight/cropImage.naturalHeight)*cropZoom:1; }
function clampCrop() {
  if(!cropImage) return;
  cropX=Math.min(0,Math.max(cropWidth-cropImage.naturalWidth*cropScale(),cropX));
  cropY=Math.min(0,Math.max(cropHeight-cropImage.naturalHeight*cropScale(),cropY));
}
function drawCrop(canvas) {
  const ctx=canvas.getContext('2d');
  ctx.setTransform(canvas.width/cropWidth,0,0,canvas.height/cropHeight,0,0);
  ctx.fillStyle='#f3f4f3'; ctx.fillRect(0,0,cropWidth,cropHeight);
  if(cropImage) ctx.drawImage(cropImage,cropX,cropY,cropImage.naturalWidth*cropScale(),cropImage.naturalHeight*cropScale());
  else { ctx.fillStyle='#646a68'; ctx.font='32px sans-serif'; ctx.textAlign='center'; ctx.fillText('684 × 1216',cropWidth/2,cropHeight/2); }
}
function resetCrop() {
  if(!cropImage || busy) return;
  cropZoom=1; $('cropZoom').value='1';
  cropX=(cropWidth-cropImage.naturalWidth*cropScale())/2; cropY=(cropHeight-cropImage.naturalHeight*cropScale())/2;
  clampCrop(); drawCrop($('cropPreview'));
}
function chooseWallpaper() {
  if(busy) return;
  const file=$('wallpaperFile').files[0], epoch=++cropEpoch;
  cropImage=null; cropPointer=null; drawCrop($('cropPreview')); syncControls();
  if(!file) { $('wallpaperResult').textContent=tr('请先选择图片'); return; }
  const url=URL.createObjectURL(file), image=new Image();
  $('wallpaperResult').textContent=tr('正在读取图片…');
  image.onload=()=>{
    URL.revokeObjectURL(url); if(epoch!==cropEpoch) return;
    if(!image.naturalWidth||!image.naturalHeight) { $('wallpaperResult').textContent=tr('图片尺寸无效'); return; }
    cropImage=image; resetCrop(); syncControls(); $('wallpaperResult').textContent=file.name;
  };
  image.onerror=()=>{ URL.revokeObjectURL(url); if(epoch===cropEpoch) $('wallpaperResult').textContent=tr('此图片无法读取，请换一张'); };
  image.src=url;
}
async function sendWallpaper() {
  if(!cropImage || busy) return;
  lock(true); let entry=null;
  try {
    await info(); if(policy.is_flash) throw Error(tr('TF 卡未就绪'));
    $('wallpaperResult').textContent=tr('正在制作 684 × 1216 壁纸…');
    const canvas=document.createElement('canvas'); canvas.width=cropWidth; canvas.height=cropHeight; drawCrop(canvas);
    let blob=null;
    for(const quality of [0.86,0.72,0.56,0.42]) { blob=await new Promise(resolve=>canvas.toBlob(resolve,'image/jpeg',quality)); if(blob && blob.size<=2097152) break; }
    if(!blob) throw Error(tr('浏览器无法生成裁剪图片'));
    if(blob.size>2097152) throw Error(tr('图片仍过大，请换一张图片'));
    if(blob.size>policy.free_bytes) throw Error(tr('TF 卡空间不足'));
    const name='pico-wallpaper-'+Date.now()+'.jpg';
    entry=createRecord({name,size:blob.size},'picture','pictures/wallpapers'); entry.file=null; entry.status='uploading';
    activeBatch=[entry]; beginTransfer(entry); renderQueue();
    const response=await upload(blob,'/image-upload?name='+encodeURIComponent(name)+'&wallpaper=1',(done,length)=>updateTransferProgress(entry,done,length));
    if(response.status!==200) throw Error(tr(response.body.error)||tr('壁纸上传失败'));
    entry.status='complete'; $('wallpaperResult').textContent=tr('已设为壁纸锁屏');
    try { await info(); if(path==='pictures/wallpapers'||path==='pictures') await loadDirectory(); } catch(error) { showError(error); }
  } catch(error) { if(entry) { entry.status='error'; entry.message=error.message; } $('wallpaperResult').textContent=error.message; }
  finally { renderQueue(); lock(false); }
}
function renderLogs() {
  const list=$('logsFiles'); list.replaceChildren();
  if(!logsState) return;
  if(!logsState.sd_ready) {
    $('logsStatus').textContent=tr('未检测到 TF 卡');
    $('logsMeta').textContent='';
    $('logsResult').textContent=tr('未检测到 TF 卡，请插卡后重新进入传输页面');
    return;
  }
  $('logsStatus').textContent=logsState.enabled?tr('日志记录已开启'):tr('日志记录已关闭');
  let meta=tr('总大小 ')+size(logsState.total_bytes||0)+tr(' · 本次已写 ')+(logsState.written_lines||0)+tr(' 行');
  if(logsState.dropped_lines) meta+=tr(' · 跳过 ')+logsState.dropped_lines;
  if(logsState.io_errors) meta+=tr(' · 错误 ')+logsState.io_errors;
  $('logsMeta').textContent=meta;
  const files=Array.isArray(logsState.files)?logsState.files:[];
  if(!files.length) {
    $('logsResult').textContent=tr('当前无日志可下载；可先在墨水屏开启系统日志。');
  } else {
    for(const item of files) {
      const row=node('li','logs-file-row');
      row.append(node('span','',item.name),node('span','meta',size(item.size||0)));
      list.append(row);
    }
    $('logsResult').textContent='';
  }
}
async function loadLogs() {
  if(busy || logsLoading) return;
  logsLoading=true; syncControls();
  $('logsResult').textContent=tr('正在读取系统日志状态…');
  try {
    const r=await request('/logs');
    if(r.status!==200) throw Error(tr(r.body.error)||tr('无法读取系统日志状态'));
    logsState=r.body; renderLogs();
  } catch(error) { logsState=null; $('logsFiles').replaceChildren(); $('logsResult').textContent=error.message; }
  finally { logsLoading=false; syncControls(); }
}
function downloadLogs() {
  if(busy || !logsState || !logsState.available) return;
  const link=document.createElement('a');
  link.href='/logs/download'; link.download='mogo-syslog.log';
  document.body?.append?.(link); link.click(); link.remove?.();
  $('logsResult').textContent=tr('开始下载 mogo-syslog.log');
}
function formatMtime(ts) {
  if(!ts || ts<1704067200) return '';
  const d=new Date(ts*1000), p=n=>String(n).padStart(2,'0');
  return d.getFullYear()+'-'+p(d.getMonth()+1)+'-'+p(d.getDate())+' '+p(d.getHours())+':'+p(d.getMinutes());
}
function renderHighlightsList() {
  const list=$('highlightsList'); list.replaceChildren();
  if(!highlightsSdReady) {
    $('highlightsResult').textContent=tr('未检测到 TF 卡，请插卡后重新进入传输页面');
    return;
  }
  if(!highlightsFiles.length) {
    $('highlightsResult').textContent=tr('暂无划线笔记，在墨水屏阅读正文长按即可划线收集句子。');
    $('highlightsPreviewTitle').textContent=tr('选择书籍预览划线');
    $('highlightsPreviewMeta').textContent='';
    $('highlightsPreview').textContent='';
    highlightsActive=null; highlightsText='';
    return;
  }
  $('highlightsResult').textContent=tr('共 ')+highlightsFiles.length+tr(' 本书有划线');
  for(const item of highlightsFiles) {
    const li=node('li','');
    const btn=node('button','highlights-item'+(highlightsActive && highlightsActive.name===item.name?' active':''));
    btn.type='button';
    const dt=formatMtime(item.mtime);
    btn.append(node('span','highlights-item-title',item.title||item.name),
      node('span','highlights-item-meta',size(item.size||0)+(dt?' · '+dt:'')));
    btn.onclick=()=>selectHighlight(item);
    li.append(btn); list.append(li);
  }
}
async function selectHighlight(item) {
  if(!item) return;
  highlightsActive=item; highlightsText='';
  const epoch=++highlightsEpoch;
  renderHighlightsList();
  $('highlightsPreviewTitle').textContent=item.title||item.name;
  const dt=formatMtime(item.mtime);
  $('highlightsPreviewMeta').textContent=item.name+' · '+size(item.size||0)+(dt?' · '+dt:'');
  $('highlightsPreview').textContent=tr('正在读取划线内容…');
  syncControls();
  try {
    const response=await fetch('/highlights/content?name='+encodeURIComponent(item.name),{cache:'no-store'});
    if(epoch!==highlightsEpoch) return;
    if(!response.ok) throw Error(tr('无法读取划线内容'));
    const text=await response.text();
    if(epoch!==highlightsEpoch) return;
    highlightsText=text;
    $('highlightsPreview').textContent=text;
  } catch(error) {
    if(epoch!==highlightsEpoch) return;
    highlightsText='';
    $('highlightsPreview').textContent=error.message;
  } finally {
    if(epoch===highlightsEpoch) syncControls();
  }
}
async function loadHighlights() {
  if(busy || highlightsLoading) return;
  highlightsLoading=true; syncControls();
  $('highlightsResult').textContent=tr('正在读取划线笔记…');
  try {
    const r=await request('/highlights');
    if(r.status!==200) throw Error(tr(r.body.error)||tr('无法读取划线列表'));
    highlightsSdReady=!!r.body.sd_ready;
    highlightsFiles=Array.isArray(r.body.files)?r.body.files:[];
    const kept=highlightsActive && highlightsFiles.find(item=>item.name===highlightsActive.name);
    highlightsActive=kept || highlightsFiles[0] || null;
    renderHighlightsList();
    if(highlightsActive) await selectHighlight(highlightsActive);
  } catch(error) {
    highlightsFiles=[]; highlightsActive=null; highlightsText='';
    $('highlightsList').replaceChildren();
    $('highlightsResult').textContent=error.message;
  } finally {
    highlightsLoading=false; syncControls();
  }
}
async function copyHighlight() {
  if(!highlightsText) return;
  try {
    if(navigator.clipboard && navigator.clipboard.writeText) {
      await navigator.clipboard.writeText(highlightsText);
    } else {
      const ta=document.createElement('textarea');
      ta.value=highlightsText; ta.style.position='fixed'; ta.style.opacity='0';
      document.body.append(ta); ta.select(); document.execCommand('copy'); ta.remove();
    }
    toast(tr('已复制全文到剪贴板'));
  } catch { toast(tr('复制失败，请手动选中复制')); }
}
function downloadHighlight() {
  if(busy || !highlightsActive) return;
  triggerDownload('/highlights/download?name='+encodeURIComponent(highlightsActive.name), highlightsActive.name);
}
function downloadAllHighlights() {
  if(busy || !highlightsFiles.length) return;
  triggerDownload('/highlights/download-all', 'mogo-highlights.txt');
  toast(tr('开始下载全部划线笔记'));
}
function route() {
  const view=['files','highlights','wallpaper','signature','logs'].includes(location.hash.slice(1))?location.hash.slice(1):'files';
  document.querySelectorAll('.view').forEach(el=>el.hidden=el.id!==view+'-view');
  document.querySelectorAll('[data-view]').forEach(el=>{ el.classList.toggle('active',el.dataset.view===view); if(el.dataset.view===view) el.setAttribute('aria-current','page'); else el.removeAttribute('aria-current'); });
  $('mobile-upload').hidden=view!=='files';
  $('pageTitle').textContent={files:tr('文件传输'),highlights:tr('划线笔记'),wallpaper:tr('锁屏壁纸'),signature:tr('状态栏签名'),logs:tr('系统日志')}[view];
  $('pageSubtitle').textContent={files:tr('书籍、字体与图片，都在你的 TF 卡里。'),highlights:tr('浏览、复制并下载你在墨水屏中收集的句子与注释。'),wallpaper:tr('把喜欢的画面，留在每一次合书之后。'),signature:tr('在阅读的页眉，留下一句话。'),logs:tr('导出本地诊断日志，帮助定位重启、刷屏与字体异常。')}[view];
  if(view==='logs') loadLogs();
  if(view==='highlights') loadHighlights();
  window.scrollTo(0,0);
}
$('editorName').oninput=updateEditorNameBudget;
$('editorForm').onsubmit=event=>{ event.preventDefault(); return submitEditor(); };
$('editorClose').onclick=$('editorCancel').onclick=()=>{ if(!busy) $('editor').close(); };
$('editor').oncancel=event=>{ if(busy) event.preventDefault(); };
$('refresh').onclick=$('retryDirectory').onclick=refresh;
$('root').onclick=()=>navigate('');
$('up').onclick=()=>navigate(path.includes('/')?path.slice(0,path.lastIndexOf('/')):'');
$('newFolder').onclick=()=>openEditor('mkdir');
$('previous').onclick=()=>{ if(!busy && !directoryLoading && page>0) { --page; return loadDirectory(); } };
$('next').onclick=()=>{ if(!busy && !directoryLoading && page+1<pages) { ++page; return loadDirectory(); } };
$('search').oninput=()=>{ selected.clear(); renderDirectory(); };
$('sort').onclick=()=>{ if(directoryLoading || !directoryReady) return; descending=!descending; $('sort').setAttribute('aria-label',descending?tr('本页名称升序排列'):tr('本页名称降序排列')); renderDirectory(); };
$('selectAll').onchange=()=>{ for(const item of filteredItems()) $('selectAll').checked?selected.add(item.name):selected.delete(item.name); renderDirectory(); };
$('clearSelection').onclick=()=>{ selected.clear(); renderDirectory(); };
$('downloadSelected').onclick=downloadSelectedFiles;
$('deleteSelected').onclick=()=>{ if(selected.size) openEditor('bulk-delete'); };
document.querySelectorAll('[data-folder]').forEach(el=>el.onclick=()=>navigate(el.dataset.folder));
$('chooseFiles').onclick=$('mobile-upload').onclick=()=>$('filePicker').click();
$('filePicker').onchange=()=>{ const files=[...$('filePicker').files]; $('filePicker').value=''; return sendFiles(files); };
$('chooseAnyFile').onclick=()=>$('genericPicker').click();
$('genericPicker').onchange=()=>{ const files=[...$('genericPicker').files]; $('genericPicker').value=''; return sendFiles(files,'file',path); };
$('dropZone').ondragover=event=>{ event.preventDefault(); if(!busy) $('dropZone').classList.add('dragover'); };
$('dropZone').ondragleave=()=>$('dropZone').classList.remove('dragover');
$('dropZone').ondrop=event=>{ event.preventDefault(); $('dropZone').classList.remove('dragover'); return sendFiles([...event.dataTransfer.files]); };
$('clearQueue').onclick=()=>{ if(!busy) { revokeRecordUrls(records); records=[]; activeBatch=[]; expandedQueue=false; renderQueue(); } };
$('expandQueue').onclick=()=>{ expandedQueue=!expandedQueue; $('queueList').classList.toggle('expanded',expandedQueue); $('expandQueue').textContent=expandedQueue?tr('收起列表'):tr('展开列表'); $('expandQueue').setAttribute('aria-expanded',String(expandedQueue)); };
$('queueFollow').onclick=()=>{
  const entry=records.find(item=>item.status==='uploading'), row=entry && queueRows.get(entry);
  if(row) $('queueList').scrollTop+=row.row.getBoundingClientRect().top-$('queueList').getBoundingClientRect().top;
};
$('signatureRetry').onclick=loadSignature; $('signatureSave').onclick=saveSignature;
$('logsRefresh').onclick=loadLogs; $('logsDownload').onclick=downloadLogs;
$('highlightsRefresh').onclick=loadHighlights;
$('highlightsDownloadAll').onclick=downloadAllHighlights;
$('highlightsCopy').onclick=copyHighlight;
$('highlightsDownload').onclick=downloadHighlight;
$('signatureText').oninput=()=>{ $('signaturePreview').textContent=$('signatureText').value; $('signaturePreview').title=$('signatureText').value; };
$('chooseWallpaper').onclick=()=>$('wallpaperFile').click(); $('wallpaperFile').onchange=chooseWallpaper;
$('cropZoom').oninput=()=>{
  if(!cropImage || busy) return;
  const next=Number($('cropZoom').value), ratio=next/cropZoom;
  cropX=cropWidth/2-(cropWidth/2-cropX)*ratio; cropY=cropHeight/2-(cropHeight/2-cropY)*ratio;
  cropZoom=next; clampCrop(); drawCrop($('cropPreview'));
};
$('cropReset').onclick=resetCrop; $('wallpaperSend').onclick=sendWallpaper;
$('cropPreview').onpointerdown=event=>{ if(!cropImage || busy) return; cropPointer={id:event.pointerId,x:event.clientX,y:event.clientY}; $('cropPreview').setPointerCapture(event.pointerId); };
$('cropPreview').onpointermove=event=>{
  if(!cropPointer || cropPointer.id!==event.pointerId || busy) return;
  const ratio=cropWidth/$('cropPreview').getBoundingClientRect().width;
  cropX+=(event.clientX-cropPointer.x)*ratio; cropY+=(event.clientY-cropPointer.y)*ratio;
  cropPointer.x=event.clientX; cropPointer.y=event.clientY; clampCrop(); drawCrop($('cropPreview'));
};
$('cropPreview').onpointerup=$('cropPreview').onpointercancel=()=>cropPointer=null;
$('cropPreview').onkeydown=event=>{
  if(!cropImage || busy || !['ArrowLeft','ArrowRight','ArrowUp','ArrowDown'].includes(event.key)) return;
  event.preventDefault(); const step=event.shiftKey?40:10;
  cropX+=event.key==='ArrowLeft'?-step:event.key==='ArrowRight'?step:0;
  cropY+=event.key==='ArrowUp'?-step:event.key==='ArrowDown'?step:0; clampCrop(); drawCrop($('cropPreview'));
};
document.addEventListener('click',event=>{ if(!event.target.closest('#rowMenu')) $('rowMenu').hidden=true; });
document.addEventListener('keydown',event=>{ if(event.key==='Escape') $('rowMenu').hidden=true; });
window.addEventListener('hashchange',route);
window.addEventListener('beforeunload',event=>{ if(busy) { event.preventDefault(); event.returnValue=''; } });
route(); renderQueue(); drawCrop($('cropPreview')); loadSignature(); refresh();
