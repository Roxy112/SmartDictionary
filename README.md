# SmartDictionary

一个使用 **Qt 6 Widgets + SQLite + Trie** 构建的本地英文词典桌面程序。它将大体量词典数据存入结构化 SQLite 数据库，用 Trie 提供快速的精确查询、前缀补全和拼写纠错，并将用户修改与基础词典分离保存。

## 特性

- 精确查询、前缀补全与基于编辑距离的拼写建议。
- 结构化词条：单词、音标、BNC 词频、词性、英文释义和中文释义分字段保存。
- 后台加载词典索引，避免启动时阻塞界面。
- 用户可新增、覆盖和删除词条；修改写入独立用户库，不会改动基础词典。
- 保留导入前的完整 `raw_definition`，方便审计和后续改进解析规则。
- 提供文本词典迁移工具和自动化冒烟测试。

## 数据架构

```text
dictionary.db       基础词典（Git LFS）
├─ entries           词条、音标、BNC 词频、原始释义
├─ senses            词性、英文释义、中文释义
└─ metadata          数据库版本与导入信息

user_dictionary.db  用户覆盖层（运行时生成，不提交）
├─ entries / senses  新增或覆盖的词条
└─ deleted_words     对基础词条的删除标记
```

启动时程序会合并基础库和用户库生成 Trie 索引；命中索引后，再按照记录 ID 从 SQLite 读取完整释义。

## 获取与构建

本项目要求：CMake 3.21+、支持 C++17 的编译器，以及 Qt 6 的 `Concurrent`、`Sql`、`Widgets` 和 `Test` 组件。

仓库中的 `dictionary.db` 由 Git LFS 管理，克隆后请先拉取大文件：

```powershell
git lfs install
git lfs pull
```

随后配置、构建并运行测试：

```powershell
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="<Qt 安装目录>" -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

可执行文件位于 `build\SmartDictionary.exe`。

## 重新迁移词典

`dictionary_importer` 可以把旧的文本词典导入为 SQLite。仅传前两个参数时生成基础词典；同时传入旧版 `clean_dict.txt` 时，会分析与基础词典的差异并生成用户覆盖库。

```powershell
build\dictionary_importer.exe real_dict.txt dictionary.db
build\dictionary_importer.exe real_dict.txt dictionary.db clean_dict.txt user_dictionary.db
```

源文本词典和用户库都是本地运行时数据，不纳入 Git；基础 `dictionary.db` 是可复现、可发布的词典快照。

## 配置

- `SMART_DICTIONARY_DATA_DIR`：指定 `dictionary.db` 所在目录。
- `SMART_DICTIONARY_USER_DIR`：指定 `user_dictionary.db` 所在目录。

未设置用户目录时，程序会优先复用基础库同目录中已有的用户库；否则写入系统的应用数据目录。

## 测试

CTest 会执行三项测试：

- `trie_smoke_test`：Trie 的插入、查询、补全、纠错与删除。
- `dictionaryrepository_smoke_test`：SQLite 数据读取，以及用户词条的新增和删除。
- `mainwindow_smoke_test`：窗口在后台加载词典后可用，并能显示补全建议。

## Windows 发布

```powershell
Copy-Item build\SmartDictionary.exe dist\ -Force
Copy-Item dictionary.db dist\ -Force
windeployqt --dir dist dist\SmartDictionary.exe
```

发布包需要保留 `dictionary.db` 以及 Qt 的 `sqldrivers/qsqlite.dll`。首次发布不必附带 `user_dictionary.db`；如需迁移已有用户修改，可单独备份并复制该文件。
