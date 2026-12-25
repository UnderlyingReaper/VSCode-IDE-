#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "core/http_routes.hpp"
#include "core/worker_handlers.hpp"

namespace fs = std::filesystem;
namespace core = include::core;
namespace editor = include::editor;
namespace proctoring = include::proctoring;
namespace storage = include::storage;

namespace
{
    using nlohmann::json;

    // Keep checks active in Release builds and let failures unwind the fixtures.
    #define CHECK(condition) do { \
        if (!(condition)) throw std::runtime_error("Line " + std::to_string(__LINE__) + ": " #condition); \
    } while (false)

    constexpr char loopback[] = "127.0.0.1";
    constexpr char adminPassword[] = "phase2-test-admin-password";
    constexpr char studentPassword[] = "phase2-test-student-password";
    constexpr uint32_t helloId = 1;

    struct TempDir
    {
        fs::path path;

        TempDir()
        {
#ifdef _WIN32
            const auto pid = _getpid();
#else
            const auto pid = getpid();
#endif
            path = fs::temp_directory_path() / ("codeforge_phase2_test_" + std::to_string(pid));
            fs::remove_all(path);
            fs::create_directories(path);
        }

        ~TempDir()
        {
            std::error_code error;
            fs::remove_all(path, error);
        }
    };

    struct Reply
    {
        std::string request;
        int status;
        json body;

        json expect(int expectedStatus, const std::string& expectedCode = "") const
        {
            const auto code = body.value("code", "");
            if (status != expectedStatus || code != expectedCode)
            {
                throw std::runtime_error(request + " expected HTTP " + std::to_string(expectedStatus) +
                                         " " + expectedCode + ", got " + std::to_string(status) + " " + code);
            }
            if (status >= 400)
                CHECK(body.at("ok") == false);
            return body;
        }
    };

    struct Account
    {
        uint32_t id;
        std::string token;
    };

    Account accountFrom(const json& body)
    {
        CHECK(body.at("ok") == true);
        auto token = body.at("token").get<std::string>();
        CHECK(token.rfind("tok_", 0) == 0);
        return {body.at("user").at("user_id").get<uint32_t>(), std::move(token)};
    }

    json credentials(const std::string& username, const std::string& password = studentPassword)
    {
        return {{"username", username}, {"password", password}};
    }

    void setTestAdminPassword()
    {
#ifdef _WIN32
        CHECK(_putenv_s("CODEFORGE_ADMIN_PASSWORD", adminPassword) == 0);
#else
        CHECK(setenv("CODEFORGE_ADMIN_PASSWORD", adminPassword, 1) == 0);
#endif
    }

    json userAction(uint32_t userId, const char* action)
    {
        return {{"user_id", userId}, {"action", action}};
    }

    json fileRequest(const char* name)
    {
        return {{"parent_id", 0}, {"name", name}, {"initial_content", "// new file"}};
    }

    json setLine(uint32_t fileId, uint32_t row, const std::string& text)
    {
        return {{"file_id", fileId}, {"op", "SET_LINE"}, {"row", row}, {"text", text}};
    }

    json cursorPosition(uint32_t fileId, uint32_t row, uint32_t col)
    {
        return {{"file_id", fileId}, {"row", row}, {"col", col}};
    }

    std::string readBytes(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        CHECK(file.is_open());
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    template <typename Record>
    Record readRecord(const std::string& path, uint32_t id)
    {
        Record record{};
        CHECK(storage::readRecordAt(path, id, record));
        return record;
    }

    struct Fixture
    {
        const fs::path workspacePath;
        const std::string usersPath;
        const std::string auditPath;
        proctoring::ConfigManager config;
        proctoring::AuditChain audit;
        proctoring::SessionManager sessions;
        editor::DirectoryTree tree;
        editor::EditorBufferManager editor;
        core::RequestQueue queue;
        core::WorkerEngine worker{queue};

        explicit Fixture(const fs::path& dir)
            : workspacePath(dir / "workspace"),
              usersPath((dir / "users.bin").string()),
              auditPath((dir / "audit.bin").string())
        {
            config.init((dir / "config.bin").string());
            audit.init(auditPath);
            sessions.init(usersPath);
            sessions.setAuditChain(&audit);
            tree.init((dir / "files.bin").string(), workspacePath.string());
            editor.initFromTree(tree);
            core::registerWorkerHandlers(worker, config, audit, sessions, tree, editor);
            worker.start();
        }

        Reply call(const std::string& action, const std::string& token = "",
                   json payload = json::object(),
                   std::unordered_map<std::string, std::string> params = {},
                   const std::string& ip = loopback)
        {
            auto job = std::make_shared<core::RequestJob>();
            job->action = action;
            job->clientIp = ip;
            job->authToken = token;
            job->payload = std::move(payload);
            job->params = std::move(params);
            auto response = job->responseBox.get_future();
            CHECK(queue.push(job));
            CHECK(response.wait_for(std::chrono::seconds(10)) == std::future_status::ready);
            const auto body = json::parse(response.get());
            return {action, job->httpStatus, body};
        }

        Account loginAdmin()
        {
            const auto body = call("AUTH_LOGIN", "", credentials("admin", adminPassword)).expect(200);
            CHECK(body.at("user").at("role") == "admin");
            return accountFrom(body);
        }

        Account registerStudent(const char* username)
        {
            const auto body = call("AUTH_REGISTER", "", credentials(username)).expect(201);
            CHECK(body.at("user").at("approval_status") == "PENDING_APPROVAL");
            return accountFrom(body);
        }

        json changeUser(const Account& admin, const Account& student, const char* action)
        {
            return call("ADMIN_USER_ACTION", admin.token, userAction(student.id, action)).expect(200).at("user");
        }

        void approve(const Account& admin, const Account& student)
        {
            CHECK(changeUser(admin, student, "APPROVE").at("approval_status") == "APPROVED");
        }

        json state(const Account& account, uint32_t fileId = helloId)
        {
            return call("EDITOR_STATE", account.token, json::object(),
                        {{"file_id", std::to_string(fileId)}}).expect(200);
        }
    };

    void expectTotals(const json& node, uint64_t bytes, uint64_t lines)
    {
        CHECK(node.at("total_bytes") == bytes);
        CHECK(node.at("total_lines") == lines);
    }

    void expectTombstone(editor::DirectoryTree& tree, const std::string& path, uint32_t fileId)
    {
        auto expected = readBytes(path);
        const auto before = readRecord<FileRecord>(path, fileId);
        CHECK(before.is_deleted == 0);
        CHECK(tree.softDeleteEntry(fileId));
        CHECK(tree.findRecord(fileId) == nullptr);

        const auto after = readRecord<FileRecord>(path, fileId);
        CHECK(after.file_id == fileId);
        CHECK(after.is_deleted == 1);

        // A tombstone updates its existing record without appending or changing other records.
        const size_t offset = sizeof(CFRGHeader) + fileId * sizeof(FileRecord);
        expected.at(offset + offsetof(FileRecord, is_deleted)) = 1;
        std::memcpy(expected.data() + offset + offsetof(FileRecord, updated_at_epoch),
                    &after.updated_at_epoch, sizeof(after.updated_at_epoch));
        CHECK(readBytes(path) == expected);
    }

    void testFilesPersistence(const fs::path& dir)
    {
        const auto binPath = (dir / "files.bin").string();
        const auto workspace = dir / "workspace";
        editor::DirectoryTree tree;
        tree.init(binPath, workspace.string());
        const auto baseline = tree.toTreeJson().at("root");
        const auto baseBytes = baseline.at("total_bytes").get<uint64_t>();
        const auto baseLines = baseline.at("total_lines").get<uint64_t>();

        const auto folder = tree.createEntry(0, "src", true, "");
        CHECK(folder.ok && folder.httpStatus == 201);
        const auto folderId = folder.fileJson.at("file_id").get<uint32_t>();
        const auto folderRecord = readRecord<FileRecord>(binPath, folderId);
        CHECK(folderRecord.file_id == folderId && folderRecord.parent_id == 0);
        CHECK(folderRecord.is_folder == 1 && folderRecord.is_deleted == 0);

        const std::string initial = "// original";
        const auto file = tree.createEntry(folderId, "notes.cpp", false, initial);
        CHECK(file.ok && file.httpStatus == 201);
        const auto fileId = file.fileJson.at("file_id").get<uint32_t>();
        const auto originalRecord = readRecord<FileRecord>(binPath, fileId);
        CHECK(originalRecord.file_id == fileId && originalRecord.parent_id == folderId);
        CHECK(originalRecord.is_folder == 0 && originalRecord.is_deleted == 0);
        CHECK(originalRecord.size_bytes == initial.size() && originalRecord.line_count == 1);
        CHECK(readBytes(workspace / "src/notes.cpp") == initial);

        editor::EditorBufferManager buffers;
        buffers.initFromTree(tree);
        const std::string expanded = initial + "\n// second line";
        const auto edit = buffers.applyEdit(fileId, "student_a",
            {{"op", "INSERT_LINE"}, {"row", 1}, {"text", "// second line"}}, tree);
        CHECK(edit.ok);
        const auto edited = readRecord<FileRecord>(binPath, fileId);
        CHECK(edited.size_bytes == expanded.size() && edited.line_count == 2);
        CHECK(readBytes(workspace / "src/notes.cpp") == expanded);
        const auto editedRoot = tree.toTreeJson().at("root");
        expectTotals(editedRoot, baseBytes + expanded.size(), baseLines + 2);
        expectTotals(editedRoot.at("children").at(1), expanded.size(), 2);

        CHECK(buffers.undoLastEdit(fileId, "student_a", tree).ok);
        const auto undone = readRecord<FileRecord>(binPath, fileId);
        CHECK(undone.size_bytes == initial.size() && undone.line_count == 1);
        CHECK(readBytes(workspace / "src/notes.cpp") == initial);
        const auto restored = tree.toTreeJson().at("root");
        expectTotals(restored, baseBytes + initial.size(), baseLines + 1);
        expectTotals(restored.at("children").at(1), initial.size(), 1);

        const auto beforeRejectedDeletes = readBytes(binPath);
        std::string error;
        CHECK(!tree.softDeleteEntry(0, &error));
        CHECK(error == "Cannot delete the root folder");
        CHECK(!tree.softDeleteEntry(folderId, &error));
        CHECK(error == "Cannot delete a non-empty folder");
        CHECK(readBytes(binPath) == beforeRejectedDeletes);

        const auto scratch = tree.createEntry(0, "scratch", true, "");
        CHECK(scratch.ok);
        const auto scratchId = scratch.fileJson.at("file_id").get<uint32_t>();
        const auto empty = tree.createEntry(scratchId, "empty.cpp", false, "");
        CHECK(empty.ok);
        const auto emptyId = empty.fileJson.at("file_id").get<uint32_t>();
        CHECK(fs::file_size(workspace / "scratch/empty.cpp") == 0);
        CHECK(buffers.getState(emptyId, tree).ok); // Load it before deletion.
        expectTombstone(tree, binPath, emptyId);
        const auto missing = buffers.getState(emptyId, tree);
        CHECK(!missing.ok && missing.httpStatus == 404 && missing.errorCode == "NOT_FOUND");
        CHECK(buffers.applyEdit(emptyId, "student_a", setLine(emptyId, 0, "// blocked"), tree).httpStatus == 404);
        expectTombstone(tree, binPath, scratchId);

        CHECK(tree.toTreeJson().at("root") == restored);
        editor::DirectoryTree reloaded;
        reloaded.init(binPath, workspace.string());
        CHECK(reloaded.findRecord(emptyId) == nullptr && reloaded.findRecord(scratchId) == nullptr);
        CHECK(reloaded.getAllRecords().at(emptyId).is_deleted == 1);
        CHECK(reloaded.getAllRecords().at(scratchId).is_deleted == 1);
        CHECK(reloaded.toTreeJson().at("root") == restored);
    }

    void testMultiUserUndo(const fs::path& dir)
    {
        Fixture app(dir);
        const auto admin = app.loginAdmin();
        const auto studentB = app.registerStudent("student_b");
        const auto studentA = app.registerStudent("student_a");
        app.approve(admin, studentB);
        app.approve(admin, studentA);

        const auto original = app.state(studentA);
        app.call("EDITOR_EDIT", studentB.token, setLine(helloId, 0, "// Student B")).expect(200);
        auto afterB = original.at("lines");
        afterB.at(0) = "// Student B";
        CHECK(app.state(studentA).at("lines") == afterB);

        app.call("EDITOR_EDIT", studentA.token, setLine(helloId, 1, "// Student A")).expect(200);
        auto afterA = afterB;
        afterA.at(1) = "// Student A";
        CHECK(app.state(studentB).at("lines") == afterA);

        const json target = {{"file_id", helloId}};
        const auto undoneA = app.call("EDITOR_UNDO", studentA.token, target).expect(200);
        CHECK(undoneA.at("lines") == afterB);
        CHECK(app.state(studentB).at("lines") == afterB);
        app.call("EDITOR_UNDO", studentA.token, target).expect(400, "VALIDATION_ERROR");

        const auto undoneB = app.call("EDITOR_UNDO", studentB.token, target).expect(200);
        CHECK(undoneB.at("lines") == original.at("lines"));
        CHECK(undoneB.at("version") == original.at("version").get<uint64_t>() + 4);
        CHECK(app.state(studentA).at("lines") == original.at("lines"));
    }

    void testOutOfOrderConcurrentUndo(const fs::path& dir)
    {
        Fixture app(dir);
        const auto admin = app.loginAdmin();
        const auto studentA = app.registerStudent("student_a");
        const auto studentB = app.registerStudent("student_b");
        app.approve(admin, studentA);
        app.approve(admin, studentB);

        const auto original = app.state(studentA).at("lines");
        CHECK(original.size() >= 5);
        const json target = {{"file_id", helloId}};

        // 1. Out-of-order undo on disjoint SET_LINE rows: A edits row 0, B edits row 4, A undoes FIRST.
        app.call("EDITOR_EDIT", studentA.token, setLine(helloId, 0, "// A line 0")).expect(200);
        app.call("EDITOR_EDIT", studentB.token, setLine(helloId, 4, "    return 42;")).expect(200);
        const auto afterAUndo = app.call("EDITOR_UNDO", studentA.token, target).expect(200).at("lines");
        CHECK(afterAUndo.at(0) == original.at(0));
        CHECK(afterAUndo.at(4) == "    return 42;");

        const auto afterBUndo = app.call("EDITOR_UNDO", studentB.token, target).expect(200).at("lines");
        CHECK(afterBUndo == original);

        // 2. Out-of-order undo with line shift: A inserts at row 0, B edits shifted row 5, A undoes FIRST.
        app.call("EDITOR_EDIT", studentA.token,
                 {{"file_id", helloId}, {"op", "INSERT_LINE"}, {"row", 0}, {"text", "// A header"}}).expect(200);
        app.call("EDITOR_EDIT", studentB.token, setLine(helloId, 5, "    return 77;")).expect(200);
        const auto shiftedUndoA = app.call("EDITOR_UNDO", studentA.token, target).expect(200).at("lines");
        CHECK(shiftedUndoA.size() == original.size());
        CHECK(shiftedUndoA.at(0) == original.at(0));
        CHECK(shiftedUndoA.at(4) == "    return 77;");

        const auto shiftedUndoB = app.call("EDITOR_UNDO", studentB.token, target).expect(200).at("lines");
        CHECK(shiftedUndoB == original);

        // 3. Interleaved REPLACE_FILE_LINES (Monaco full-buffer payloads): A changes row 0, B changes row 4, A undoes FIRST.
        auto linesA = original;
        linesA.at(0) = "// Full replace by A";
        app.call("EDITOR_EDIT", studentA.token,
                 {{"file_id", helloId}, {"op", "REPLACE_FILE_LINES"}, {"lines", linesA}}).expect(200);
        auto linesB = linesA;
        linesB.at(4) = "    return 99;";
        app.call("EDITOR_EDIT", studentB.token,
                 {{"file_id", helloId}, {"op", "REPLACE_FILE_LINES"}, {"lines", linesB}}).expect(200);

        const auto replaceUndoA = app.call("EDITOR_UNDO", studentA.token, target).expect(200).at("lines");
        CHECK(replaceUndoA.at(0) == original.at(0));
        CHECK(replaceUndoA.at(4) == "    return 99;");
        const auto replaceUndoB = app.call("EDITOR_UNDO", studentB.token, target).expect(200).at("lines");
        CHECK(replaceUndoB == original);

        // 4. Bounded undo stack (MAX_UNDO_DEPTH = 50): 55 edits retain only newest 50.
        app.call("ADMIN_CONFIG_PUT", admin.token, {{"max_edits_per_window", 200}}).expect(200);
        for (size_t i = 0; i < editor::EditorBufferManager::MAX_UNDO_DEPTH + 5; ++i)
        {
            app.call("EDITOR_EDIT", studentA.token, setLine(helloId, 0, "// edit " + std::to_string(i))).expect(200);
        }
        for (size_t i = 0; i < editor::EditorBufferManager::MAX_UNDO_DEPTH; ++i)
        {
            app.call("EDITOR_UNDO", studentA.token, target).expect(200);
        }
        app.call("EDITOR_UNDO", studentA.token, target).expect(400, "VALIDATION_ERROR");
        CHECK(app.state(studentA).at("lines").at(0) == "// edit 4");
    }

    void testEditorWriteFirstAtomicity(const fs::path& dir)
    {
        Fixture app(dir);
        const auto admin = app.loginAdmin();
        const auto studentA = app.registerStudent("student_a");
        app.approve(admin, studentA);

        const fs::path helloPath = app.workspacePath / "hello.cpp";
        const fs::path backupPath = app.workspacePath / "hello.cpp.bak";
        const auto initialState = app.state(studentA);
        const auto initialVersion = initialState.at("version").get<uint64_t>();
        const auto initialLines = initialState.at("lines");

        // Inject deterministic I/O failure on applyEdit: RAM, version, and undo stack must stay untouched.
        fs::rename(helloPath, backupPath);
        fs::create_directory(helloPath);
        app.call("EDITOR_EDIT", studentA.token, setLine(helloId, 0, "// must fail")).expect(500, "INTERNAL_ERROR");
        fs::remove(helloPath);
        fs::rename(backupPath, helloPath);

        const auto afterFailedEdit = app.state(studentA);
        CHECK(afterFailedEdit.at("version") == initialVersion);
        CHECK(afterFailedEdit.at("lines") == initialLines);
        app.call("EDITOR_UNDO", studentA.token, {{"file_id", helloId}}).expect(400, "VALIDATION_ERROR");

        // Perform 1 valid edit, then inject I/O failure on undoLastEdit: stack entry, RAM, and version must stay intact.
        app.call("EDITOR_EDIT", studentA.token, setLine(helloId, 0, "// valid edit")).expect(200);
        const auto editedState = app.state(studentA);
        CHECK(editedState.at("version") == initialVersion + 1);

        fs::rename(helloPath, backupPath);
        fs::create_directory(helloPath);
        app.call("EDITOR_UNDO", studentA.token, {{"file_id", helloId}}).expect(500, "INTERNAL_ERROR");
        fs::remove(helloPath);
        fs::rename(backupPath, helloPath);

        const auto afterFailedUndo = app.state(studentA);
        CHECK(afterFailedUndo.at("version") == initialVersion + 1);
        CHECK(afterFailedUndo.at("lines") == editedState.at("lines"));

        // Once disk path recovers, the unpopped undo entry still succeeds cleanly.
        const auto recoveredUndo = app.call("EDITOR_UNDO", studentA.token, {{"file_id", helloId}}).expect(200);
        CHECK(recoveredUndo.at("lines") == initialLines);
        CHECK(recoveredUndo.at("version") == initialVersion + 2);
    }

    void expectCursor(const json& cursor, const char* username, uint32_t row, uint32_t col)
    {
        CHECK(cursor.at("username") == username);
        CHECK(cursor.at("row") == row && cursor.at("col") == col);
        CHECK(cursor.at("updated_at_epoch").get<uint64_t>() > 0);
    }

    void testCursors(const fs::path& dir)
    {
        Fixture app(dir);
        const auto admin = app.loginAdmin();
        const auto studentA = app.registerStudent("student_a");
        const auto studentB = app.registerStudent("student_b");
        app.approve(admin, studentA);
        app.approve(admin, studentB);
        const auto created = app.call("FILES_CREATE", admin.token, fileRequest("other.cpp")).expect(201);
        const auto otherId = created.at("file").at("file_id").get<uint32_t>();

        app.call("EDITOR_CURSOR", studentB.token, cursorPosition(helloId, 2, 3)).expect(200);
        app.call("EDITOR_CURSOR", studentA.token, cursorPosition(helloId, 1, 0)).expect(200);
        const auto both = app.state(studentA).at("cursors");
        CHECK(both.size() == 2);
        expectCursor(both.at(0), "student_a", 1, 0);
        expectCursor(both.at(1), "student_b", 2, 3);

        app.call("EDITOR_CURSOR", studentA.token, cursorPosition(otherId, 0, 4)).expect(200);
        const auto oldFile = app.state(studentB).at("cursors");
        const auto newFile = app.state(studentB, otherId).at("cursors");
        CHECK(oldFile.size() == 1 && newFile.size() == 1);
        expectCursor(oldFile.at(0), "student_b", 2, 3);
        expectCursor(newFile.at(0), "student_a", 0, 4);

        app.call("AUTH_LOGOUT", studentA.token).expect(200);
        CHECK(app.state(studentB, otherId).at("cursors").empty());
        CHECK(app.state(studentB).at("cursors") == oldFile);
        app.call("AUTH_ME", studentA.token).expect(401, "UNAUTHORIZED");
    }

    void expectUserState(const json& user, const char* status, bool locked, uint32_t violations)
    {
        CHECK(user.at("approval_status") == status);
        CHECK(user.at("is_screen_locked") == locked);
        CHECK(user.at("violation_count") == violations);
    }

    UserRecord reloadUser(const Fixture& app, const Account& account)
    {
        proctoring::SessionManager reloaded;
        reloaded.init(app.usersPath);
        const auto* user = reloaded.findUserById(account.id);
        CHECK(user != nullptr);
        return *user;
    }

    void testLockoutAndUserActions(const fs::path& dir)
    {
        Fixture app(dir);
        const auto admin = app.loginAdmin();
        const auto studentA = app.registerStudent("student_a");
        const auto studentB = app.registerStudent("student_b");
        app.approve(admin, studentA);
        app.approve(admin, studentB);
        app.call("EDITOR_CURSOR", studentA.token, cursorPosition(helloId, 1, 0)).expect(200);
        app.call("EDITOR_CURSOR", studentB.token, cursorPosition(helloId, 2, 0)).expect(200);
        const auto before = app.state(admin);
        CHECK(before.at("cursors").size() == 2);
        const auto helloPath = app.workspacePath / "hello.cpp";
        const auto fileBefore = readBytes(helloPath);

        const auto violation = app.call("PROCTOR_VIOLATION", studentA.token,
                                        {{"reason", "TAB_SWITCH"}, {"file_id", helloId}}).expect(200);
        expectUserState(violation, "LOCKED_OUT", true, 1);
        app.call("EDITOR_EDIT", studentA.token, setLine(helloId, 0, "// blocked")).expect(403, "LOCKED_OUT");
        const auto locked = app.state(admin);
        CHECK(locked.at("cursors").size() == 1);
        expectCursor(locked.at("cursors").at(0), "student_b", 2, 0);
        CHECK(locked.at("lines") == before.at("lines") && locked.at("version") == before.at("version"));
        CHECK(readBytes(helloPath) == fileBefore); // SEC-02

        const auto persisted = reloadUser(app, studentA);
        CHECK(persisted.approval_status == STATUS_LOCKED_OUT);
        CHECK(persisted.is_screen_locked == 1 && persisted.violation_count == 1);

        app.call("ADMIN_USER_ACTION", admin.token, userAction(studentA.id, "INVALID")).expect(400, "VALIDATION_ERROR");
        app.call("ADMIN_USER_ACTION", admin.token, userAction(admin.id, "LOCK")).expect(400, "VALIDATION_ERROR");
        app.call("ADMIN_USER_ACTION", admin.token, userAction(99999, "APPROVE")).expect(404, "NOT_FOUND");

        const auto rejected = app.call("ADMIN_USER_ACTION", admin.token, userAction(studentA.id, "APPROVE"))
            .expect(400, "VALIDATION_ERROR");
        CHECK(rejected.at("error") == "Locked students must be unlocked with 'UNLOCK'");
        app.call("EDITOR_EDIT", studentA.token, setLine(helloId, 0, "// still blocked")).expect(403, "LOCKED_OUT");
        expectUserState(app.changeUser(admin, studentA, "UNLOCK"), "APPROVED", false, 1);
        const auto unlocked = reloadUser(app, studentA);
        CHECK(unlocked.approval_status == STATUS_APPROVED);
        CHECK(unlocked.is_screen_locked == 0 && unlocked.violation_count == 1);
        app.call("EDITOR_EDIT", studentA.token, setLine(helloId, 0, "// unlocked")).expect(200);
        CHECK(app.state(admin).at("lines").at(0) == "// unlocked");
    }

    void testWorkerPolicy(const fs::path& dir)
    {
        Fixture app(dir);
        const auto admin = app.loginAdmin();
        const auto student = app.registerStudent("student_a");
        const auto subnetStudent = app.registerStudent("student_b");
        app.call("FILES_TREE", student.token).expect(403, "PENDING_APPROVAL");
        app.call("EDITOR_EDIT", student.token, setLine(helloId, 0, "// pending")).expect(403, "PENDING_APPROVAL");
        app.approve(admin, student);
        app.approve(admin, subnetStudent);
        app.call("ADMIN_AUDIT_GET", student.token).expect(403, "FORBIDDEN_ROLE");

        // A different IP in the same allowed subnet still violates the session binding.
        constexpr char changedIp[] = "127.0.0.2";
        app.call("EDITOR_CURSOR", subnetStudent.token, cursorPosition(helloId, 0, 0)).expect(200);
        const auto eventsBeforeSubnetLock = app.call("ADMIN_AUDIT_GET", admin.token).expect(200).at("events").size();
        app.call("AUTH_ME", subnetStudent.token, json::object(), {}, changedIp).expect(403, "SUBNET_BLOCKED");
        app.call("AUTH_ME", subnetStudent.token, json::object(), {}, changedIp).expect(403, "SUBNET_BLOCKED");
        app.call("FILES_TREE", subnetStudent.token, json::object(), {}, changedIp).expect(403, "SUBNET_BLOCKED");
        const auto subnetLock = reloadUser(app, subnetStudent);
        CHECK(storage::readFixedString(subnetLock.bound_ip, sizeof(subnetLock.bound_ip)) == loopback);
        CHECK(subnetLock.approval_status == STATUS_LOCKED_OUT);
        CHECK(subnetLock.is_screen_locked == 1 && subnetLock.violation_count == 1);
        CHECK(app.state(admin).at("cursors").empty());
        expectUserState(app.call("AUTH_ME", subnetStudent.token).expect(200).at("user"), "LOCKED_OUT", true, 1);
        app.call("FILES_TREE", subnetStudent.token).expect(403, "LOCKED_OUT");
        const auto events = app.call("ADMIN_AUDIT_GET", admin.token).expect(200).at("events");
        CHECK(events.size() == eventsBeforeSubnetLock + 1);
        CHECK(events.back().at("event_type") == "VIOLATION_SUBNET");
        CHECK(events.back().at("actor") == "student_b");

        // Make the user file unavailable while the worker handles an authenticated violation report.
        expectUserState(app.changeUser(admin, subnetStudent, "UNLOCK"), "APPROVED", false, 1);
        const auto usersBackup = app.usersPath + ".bak";
        fs::rename(app.usersPath, usersBackup);
        app.call("PROCTOR_VIOLATION", subnetStudent.token, {{"reason", "OTHER"}}, {}, changedIp)
            .expect(403, "SUBNET_BLOCKED");
        fs::rename(usersBackup, app.usersPath);
        CHECK(reloadUser(app, subnetStudent).approval_status == STATUS_APPROVED);
        expectUserState(app.call("AUTH_ME", subnetStudent.token).expect(200).at("user"), "LOCKED_OUT", true, 2);
        app.call("EDITOR_EDIT", subnetStudent.token, setLine(helloId, 0, "// blocked")).expect(403, "LOCKED_OUT");

        app.call("ADMIN_CONFIG_PUT", admin.token, {{"workspace_lock_readonly", true}}).expect(200);
        const auto blockedEdit = setLine(helloId, 0, "// read-only");
        app.call("EDITOR_EDIT", student.token, blockedEdit).expect(403, "WORKSPACE_READONLY");
        app.call("FILES_CREATE", student.token, fileRequest("blocked.cpp")).expect(403, "WORKSPACE_READONLY");
        CHECK(!fs::exists(app.workspacePath / "blocked.cpp"));
        CHECK(app.state(student).at("lines").at(0) != "// read-only");
        app.call("EDITOR_EDIT", admin.token, blockedEdit).expect(200);
        CHECK(app.state(student).at("lines").at(0) == "// read-only");

        // Disable strict lock for this test so violations can be interleaved with rated edits.
        constexpr int maxEdits = 3;
        app.call("ADMIN_CONFIG_PUT", admin.token, {
            {"workspace_lock_readonly", false}, {"max_edits_per_window", maxEdits},
            {"rate_limit_window_sec", 60}, {"strict_screen_lock_mode", false}
        }).expect(200);

        const auto report = json{{"reason", "OTHER"}};
        for (int i = 0; i < maxEdits; ++i)
        {
            app.call("FILES_TREE", student.token).expect(200);
            app.call("EDITOR_CURSOR", student.token, cursorPosition(helloId, 0, i)).expect(200);
            app.call("PROCTOR_VIOLATION", student.token, report).expect(200);
            app.call("EDITOR_EDIT", student.token, setLine(helloId, 0, "// rated " + std::to_string(i))).expect(200);
        }
        const auto saturated = app.state(student);
        app.call("EDITOR_EDIT", student.token, setLine(helloId, 0, "// rate limited")).expect(429, "RATE_LIMITED");
        app.call("FILES_TREE", student.token).expect(200);
        app.call("EDITOR_CURSOR", student.token, cursorPosition(helloId, 0, 5)).expect(200);
        expectUserState(app.call("PROCTOR_VIOLATION", student.token, report).expect(200),
                        "APPROVED", false, maxEdits + 1);
        const auto afterLimit = app.state(student);
        CHECK(afterLimit.at("lines") == saturated.at("lines"));
        CHECK(afterLimit.at("version") == saturated.at("version"));
        expectCursor(afterLimit.at("cursors").at(0), "student_a", 0, 5); // SEC-06
    }

    void flipAuditByte(const std::string& path, uint32_t eventId)
    {
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        CHECK(file.is_open());
        const std::streamoff offset = sizeof(CFRGHeader) + eventId * sizeof(AuditRecord) +
                                      offsetof(AuditRecord, details);
        char byte = 0;
        file.seekg(offset);
        CHECK(file.get(byte));
        CHECK(byte != '\0');
        file.seekp(offset);
        file.put(static_cast<char>(byte ^ 1)).flush();
        CHECK(file.good());
    }

    void expectTamper(const proctoring::AuditChain& audit, uint32_t eventId)
    {
        const auto result = audit.verifyIntegrity();
        CHECK(!result.integrity_valid);
        CHECK(result.tampered_event_id == eventId);
        CHECK(result.checked_nodes == static_cast<size_t>(eventId) + 1);
    }

    void testAuditChain(const fs::path& dir)
    {
        Fixture app(dir);
        const auto admin = app.loginAdmin();
        const auto registered = app.registerStudent("student_a");
        const auto student = accountFrom(app.call("AUTH_LOGIN", "", credentials("student_a")).expect(200));
        CHECK(registered.id == student.id && registered.token != student.token);
        app.approve(admin, student);

        constexpr char githubPat[] = "ghp_synthetic_phase2_test_pat";
        const auto config = app.call("ADMIN_CONFIG_PUT", admin.token,
            {{"github_pat", githubPat}, {"github_repo_slug", "codeforge/test"}}).expect(200).at("config");
        CHECK(config.at("has_github_pat") == true && !config.contains("github_pat"));
        app.call("FILES_CREATE", student.token, fileRequest("audited.cpp")).expect(201);

        for (const auto* reason : {"TAB_SWITCH", "FULLSCREEN_EXIT", "SUBNET_MISMATCH", "OTHER"})
            app.call("PROCTOR_VIOLATION", student.token, {{"reason", reason}}).expect(200);
        app.changeUser(admin, student, "LOCK");
        app.changeUser(admin, student, "UNLOCK");
        app.call("AUTH_LOGOUT", student.token).expect(200);

        const auto adminRecord = readRecord<UserRecord>(app.usersPath, admin.id);
        const auto studentRecord = readRecord<UserRecord>(app.usersPath, student.id);
        const std::vector<std::string> secrets = {
            adminPassword, studentPassword, admin.token, registered.token, student.token, githubPat,
            storage::readFixedString(adminRecord.password_hash, sizeof(adminRecord.password_hash)),
            storage::readFixedString(studentRecord.password_hash, sizeof(studentRecord.password_hash))
        };
        for (const auto& secret : secrets)
            CHECK(!secret.empty());

        const auto events = app.call("ADMIN_AUDIT_GET", admin.token).expect(200).at("events");
        const std::vector<std::pair<std::string, std::string>> expected = {
            {"AUTH_LOGIN", "admin"}, {"AUTH_REGISTER", "student_a"}, {"AUTH_LOGIN", "student_a"},
            {"USER_APPROVED", "admin"}, {"CONFIG_UPDATED", "admin"}, {"FILE_CREATED", "student_a"},
            {"VIOLATION_TAB", "student_a"}, {"VIOLATION_FULLSCREEN", "student_a"},
            {"VIOLATION_SUBNET", "student_a"}, {"VIOLATION_OTHER", "student_a"},
            {"USER_LOCKED", "admin"}, {"USER_UNLOCKED", "admin"}, {"AUTH_LOGOUT", "student_a"}
        };
        size_t matched = 0;
        uint32_t tamperedId = 0;
        std::string previousHash = proctoring::AuditChain::genesisHash();
        for (const auto& event : events)
        {
            const auto details = event.at("details").get<std::string>();
            for (const auto& secret : secrets)
                CHECK(details.find(secret) == std::string::npos);
            CHECK(event.at("prev_hash") == previousHash);
            previousHash = event.at("curr_hash").get<std::string>();
            CHECK(previousHash.size() == 64);
            if (event.at("event_type") == "CONFIG_UPDATED")
                tamperedId = event.at("event_id").get<uint32_t>();
            if (matched < expected.size() && event.at("event_type") == expected[matched].first &&
                event.at("actor") == expected[matched].second)
                ++matched;
        }
        CHECK(matched == expected.size() && tamperedId > 0);

        const auto verified = app.call("ADMIN_AUDIT_VERIFY", admin.token).expect(200);
        CHECK(verified.at("integrity_valid") == true);
        CHECK(verified.at("checked_nodes") == events.size());
        CHECK(verified.at("tampered_event_id") == -1);

        proctoring::AuditChain reloaded;
        reloaded.init(app.auditPath);
        CHECK(reloaded.toEventsJson().at("events") == events);
        CHECK(reloaded.toVerifyJson() == verified);

        flipAuditByte(app.auditPath, tamperedId);
        expectTamper(app.audit, tamperedId); // SEC-08 with the worker still running.
        const auto tampered = app.call("ADMIN_AUDIT_VERIFY", admin.token).expect(200);
        CHECK(tampered.at("integrity_valid") == false && tampered.at("tampered_event_id") == tamperedId);
        reloaded.init(app.auditPath);
        expectTamper(reloaded, tamperedId);

        // Restore the changed byte, then leave only the valid prefix on disk.
        flipAuditByte(app.auditPath, tamperedId);
        const auto prefixCount = static_cast<uint32_t>(events.size() - 1);
        {
            std::fstream file(app.auditPath, std::ios::binary | std::ios::in | std::ios::out);
            CHECK(file.seekp(offsetof(CFRGHeader, record_count)));
            CHECK(file.write(reinterpret_cast<const char*>(&prefixCount), sizeof(prefixCount)).flush());
        }
        fs::resize_file(app.auditPath, sizeof(CFRGHeader) + prefixCount * sizeof(AuditRecord));
        const auto rollback = app.audit.verifyIntegrity();
        CHECK(!rollback.integrity_valid);
        CHECK(rollback.checked_nodes == prefixCount);
        CHECK(rollback.tampered_event_id == prefixCount);
    }

    struct HttpServer
    {
        httplib::Server server;
        std::thread listener;

        int start(core::RequestQueue& queue)
        {
            core::setupRoutes(server, queue);
            server.new_task_queue = [] { return new httplib::ThreadPool(2); };
            int port = server.bind_to_any_port("127.0.0.1");
            if (port <= 0)
                throw std::runtime_error("Live HTTP test requires binding a socket on 127.0.0.1");
            assert(port > 0);
            listener = std::thread([this] { server.listen_after_bind(); });
            server.wait_until_ready();
            CHECK(server.is_running());
            return port;
        }

        ~HttpServer()
        {
            if (listener.joinable())
            {
                server.stop();
                listener.join();
            }
        }
    };

    httplib::Headers bearer(const std::string& token)
    {
        if (token.empty()) return {};
        return {{"Authorization", "Bearer " + token}};
    }

    Reply httpReply(const std::string& path, const httplib::Result& result)
    {
        if (!result)
            throw std::runtime_error(path + " failed: " + httplib::to_string(result.error()));
        return {path, result->status, json::parse(result->body)};
    }

    void testLiveHttp(const fs::path& dir)
    {
        Fixture app(dir);
        HttpServer server;
        const int port = server.start(app.queue);
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(5);
        client.set_read_timeout(5);
        client.set_write_timeout(5);

        const auto get = [&](const std::string& path, const std::string& token = "") {
            return httpReply(path, client.Get(path, bearer(token)));
        };
        const auto post = [&](const std::string& path, const json& body, const std::string& token = "") {
            return httpReply(path, client.Post(path, bearer(token), body.dump(), "application/json"));
        };

        CHECK(get("/api/ping").expect(200).at("status") == "alive");
        const auto registered = accountFrom(post("/api/auth/register", credentials("student_a")).expect(201));
        const auto student = accountFrom(post("/api/auth/login", credentials("student_a")).expect(200));
        CHECK(registered.id == student.id && registered.token != student.token);
        get("/api/files/tree", student.token).expect(403, "PENDING_APPROVAL");

        const auto admin = accountFrom(post("/api/auth/login", credentials("admin", adminPassword)).expect(200));
        const auto approved = post("/admin/users/action", userAction(student.id, "APPROVE"), admin.token).expect(200);
        expectUserState(approved.at("user"), "APPROVED", false, 0);
        const auto studentB = accountFrom(post("/api/auth/register", credentials("student_b")).expect(201));
        post("/admin/users/action", userAction(studentB.id, "APPROVE"), admin.token).expect(200);
        get("/admin/audit", student.token).expect(403, "FORBIDDEN_ROLE");

        const auto root = get("/api/files/tree", student.token).expect(200).at("root");
        CHECK(root.at("children").at(0).at("name") == "hello.cpp");
        const auto fileId = root.at("children").at(0).at("file_id").get<uint32_t>();
        const auto created = post("/api/files/create", fileRequest("http.cpp"), student.token).expect(201);
        CHECK(created.at("file").at("name") == "http.cpp");
        const auto otherId = created.at("file").at("file_id").get<uint32_t>();

        const std::string statePath = "/api/editor/state?file_id=" + std::to_string(fileId);
        const auto original = get(statePath, student.token).expect(200).at("lines");
        post("/api/cursor", cursorPosition(fileId, 1, 2), studentB.token).expect(200);
        post("/api/cursor", cursorPosition(fileId, 0, 3), student.token).expect(200);
        post("/api/edit", setLine(fileId, 0, "// HTTP edit"), student.token).expect(200);
        const auto edited = get(statePath, student.token).expect(200);
        CHECK(edited.at("lines").at(0) == "// HTTP edit");
        CHECK(edited.at("cursors").size() == 2);
        expectCursor(edited.at("cursors").at(0), "student_a", 0, 3);
        expectCursor(edited.at("cursors").at(1), "student_b", 1, 2);

        const std::string otherState = "/api/editor/state?file_id=" + std::to_string(otherId);
        post("/api/cursor", cursorPosition(otherId, 0, 1), studentB.token).expect(200);
        CHECK(get(statePath, student.token).expect(200).at("cursors").size() == 1);
        const auto moved = get(otherState, student.token).expect(200).at("cursors");
        CHECK(moved.size() == 1);
        expectCursor(moved.at(0), "student_b", 0, 1);
        post("/api/auth/logout", json::object(), studentB.token).expect(200);
        CHECK(get(otherState, student.token).expect(200).at("cursors").empty());

        const auto undone = post("/api/undo", {{"file_id", fileId}}, student.token).expect(200);
        CHECK(undone.at("lines") == original);
        const auto locked = post("/api/violation",
                                 {{"reason", "TAB_SWITCH"}, {"file_id", fileId}}, student.token).expect(200);
        expectUserState(locked, "LOCKED_OUT", true, 1);
        post("/api/edit", setLine(fileId, 0, "// blocked HTTP edit"), student.token).expect(403, "LOCKED_OUT");
        const auto state = get(statePath, admin.token).expect(200);
        CHECK(state.at("cursors").empty() && state.at("lines") == original);

        post("/api/auth/logout", json::object(), student.token).expect(200);
        get("/api/files/tree", student.token).expect(401, "UNAUTHORIZED");
        const auto audit = get("/admin/audit", admin.token).expect(200).at("events");
        CHECK(audit.back().at("event_type") == "AUTH_LOGOUT");
        CHECK(audit.back().at("actor") == "student_a");
        const auto verified = get("/admin/audit/verify", admin.token).expect(200);
        CHECK(verified.at("integrity_valid") == true && verified.at("checked_nodes") == audit.size());
    }
}

int main()
{
    try
    {
        setTestAdminPassword();
        TempDir tmp;
        testFilesPersistence(tmp.path / "files");
        testMultiUserUndo(tmp.path / "undo");
        testOutOfOrderConcurrentUndo(tmp.path / "undo_concurrent");
        testEditorWriteFirstAtomicity(tmp.path / "write_first");
        testCursors(tmp.path / "cursors");
        testLockoutAndUserActions(tmp.path / "lockout");
        testWorkerPolicy(tmp.path / "policy");
        testAuditChain(tmp.path / "audit");
        std::cout << "Phase 2 persistence, editor, cursor, lockout, policy, and audit tests PASSED.\n";
        testLiveHttp(tmp.path / "http");
        std::cout << "Phase 2 live HTTP round-trip test PASSED.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Phase 2 test failed: " << error.what() << '\n';
        return 1;
    }
}
