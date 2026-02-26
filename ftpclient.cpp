#include "FTPClient.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <shlobj.h>     // 添加这个头文件，包含 SHGetFolderPath
#include <direct.h>     // 添加这个头文件，包含目录操作函数

#pragma comment(lib, "shell32.lib")  // 链接 shell32.lib 库

using namespace std;

CFTPClient::CFTPClient() {
    m_controlSocket = INVALID_SOCKET;
    m_dataSocket = INVALID_SOCKET;
    m_state = STATE_DISCONNECTED;
    m_mode = TRANSFER_BINARY;
    m_passiveMode = TRUE;
    m_dataPort = 0;

    memset(m_response, 0, sizeof(m_response));
    memset(m_currentDir, 0, sizeof(m_currentDir));
    memset(&m_session, 0, sizeof(SessionInfo));
    memset(m_sessionToken, 0, sizeof(m_sessionToken));

    // 获取配置文件路径
    GetConfigPath();

    // 尝试加载保存的会话
    LoadSession();
}

CFTPClient::~CFTPClient() {
    Disconnect();
}

BOOL CFTPClient::Connect(const char* server, int port) {
    // 初始化Winsock
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        printf("WSAStartup failed\n");
        return FALSE;
    }

    // 创建控制连接socket
    m_controlSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_controlSocket == INVALID_SOCKET) {
        printf("Socket creation failed: %d\n", WSAGetLastError());
        WSACleanup();
        return FALSE;
    }

    // 解析服务器地址
    m_serverAddr.sin_family = AF_INET;
    m_serverAddr.sin_port = htons(port);

    // 尝试将服务器地址作为IP地址解析
    m_serverAddr.sin_addr.s_addr = inet_addr(server);
    if (m_serverAddr.sin_addr.s_addr == INADDR_NONE) {
        // 如果不是IP地址，则作为主机名解析
        hostent* host = gethostbyname(server);
        if (host == NULL) {
            printf("Cannot resolve server name: %s\n", server);
            closesocket(m_controlSocket);
            WSACleanup();
            return FALSE;
        }
        memcpy(&m_serverAddr.sin_addr, host->h_addr_list[0], host->h_length);
    }

    // 连接到服务器
    if (connect(m_controlSocket, (sockaddr*)&m_serverAddr, sizeof(m_serverAddr)) == SOCKET_ERROR) {
        printf("Connection failed: %d\n", WSAGetLastError());
        closesocket(m_controlSocket);
        WSACleanup();
        return FALSE;
    }

    // 读取欢迎消息
    if (!ReadResponse(m_response, sizeof(m_response))) {
        printf("Failed to read welcome message\n");
        closesocket(m_controlSocket);
        WSACleanup();
        return FALSE;
    }

    printf("%s", m_response);

    if (strncmp(m_response, "220", 3) == 0) {
        m_state = STATE_CONNECTED;

        // 短暂延迟，确保连接稳定
        Sleep(100);

        // 尝试使用保存的会话自动登录
        if (m_session.isValid && strlen(m_session.sessionToken) > 0) {
            printf("Found saved session. Attempting auto-login...\n");
            if (ValidateSession()) {
                printf("Auto-login successful!\n");
            }
        }

        return TRUE;
    }

    return FALSE;
}

BOOL CFTPClient::Login(const char* username, const char* password) {
    if (m_state < STATE_CONNECTED) {
        printf("Not connected to server\n");
        return FALSE;
    }

    char command[256];
    char response[BUFFER_SIZE];
    int retryCount = 0;

    while (retryCount < MAX_RETRY_COUNT) {
        // 发送用户名
        sprintf_s(command, sizeof(command), "USER %s\r\n", username);
        if (!SendCommand(command, response, sizeof(response))) {
            retryCount++;
            continue;
        }
        printf("%s", response);

        if (strncmp(response, "331", 3) != 0) {
            printf("Unexpected response to USER command\n");
            return FALSE;
        }

        // 发送密码
        sprintf_s(command, sizeof(command), "PASS %s\r\n", password);
        if (!SendCommand(command, response, sizeof(response))) {
            retryCount++;
            continue;
        }
        printf("%s", response);

        if (strncmp(response, "230", 3) == 0) {
            m_state = STATE_LOGGED_IN;
            strcpy_s(m_session.username, username);
            m_session.loginTime = time(NULL);
            m_session.lastActiveTime = time(NULL);
            m_session.isValid = TRUE;

            // 从响应中提取会话Token
            const char* tokenStart = strstr(response, "Token: ");
            if (tokenStart) {
                tokenStart += 7; // 跳过 "Token: "
                const char* tokenEnd = strchr(tokenStart, '\r');
                if (tokenEnd) {
                    int tokenLen = (int)(tokenEnd - tokenStart);
                    strncpy_s(m_session.sessionToken, tokenLen + 1, tokenStart, tokenLen);
                }
            }

            // 获取当前目录
            GetCurrentDirectory(m_currentDir, sizeof(m_currentDir));

            // 设置传输模式为二进制
            if (m_mode == TRANSFER_BINARY) {
                SendCommand("TYPE I\r\n", response, sizeof(response));
            }

            // 保存会话
            SaveSession();

            printf("Login successful! Session token: %s\n", m_session.sessionToken);
            return TRUE;
        }
        else {
            printf("Login failed: %s", response);
            return FALSE;
        }
    }

    printf("Login failed after %d retries\n", MAX_RETRY_COUNT);
    return FALSE;
}

BOOL CFTPClient::Register(const char* username, const char* password, const char* email) {
    if (m_state < STATE_CONNECTED) {
        printf("Not connected to server\n");
        return FALSE;
    }

    char command[512];
    char response[BUFFER_SIZE];

    // 确保参数不为空且格式正确
    if (username == NULL || strlen(username) == 0 ||
        password == NULL || strlen(password) == 0) {
        printf("Username and password are required\n");
        return FALSE;
    }

    // 构建注册命令 - 确保格式正确
    if (email && strlen(email) > 0) {
        // 有邮箱：REGISTER username password email
        sprintf_s(command, sizeof(command), "REGISTER %s %s %s\r\n",
            username, password, email);
    }
    else {
        // 无邮箱：REGISTER username password
        sprintf_s(command, sizeof(command), "REGISTER %s %s\r\n",
            username, password);
    }

    printf("Sending registration command: %s", command);

    // 发送命令
    if (!SendCommand(command, response, sizeof(response))) {
        printf("Failed to send registration command\n");
        return FALSE;
    }

    printf("Server response: %s", response);

    // 检查注册是否成功
    if (strncmp(response, "230", 3) == 0 ||
        strstr(response, "success") != NULL ||
        strstr(response, "successfully") != NULL) {
        printf("Registration successful! You can now login with your credentials.\n");
        return TRUE;
    }
    else if (strstr(response, "exists") != NULL) {
        printf("Registration failed: Username already exists.\n");
    }
    else if (strstr(response, "Usage") != NULL) {
        printf("Registration failed: Incorrect command format.\n");
    }
    else {
        printf("Registration failed: %s", response);
    }

    return FALSE;
}

BOOL CFTPClient::Logout() {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    char response[BUFFER_SIZE];

    // 发送LOGOUT命令
    if (SendCommand("LOGOUT\r\n", response, sizeof(response))) {
        printf("%s", response);
    }

    // 清除会话信息
    ClearSession();

    // 删除保存的会话文件
    DeleteFileA(m_configPath);

    m_state = STATE_CONNECTED;
    printf("Logged out successfully\n");

    return TRUE;
}

void CFTPClient::Disconnect() {
    if (m_state >= STATE_LOGGED_IN) {
        Logout();
    }

    if (m_controlSocket != INVALID_SOCKET) {
        SendCommand("QUIT\r\n", NULL, 0);
        closesocket(m_controlSocket);
        m_controlSocket = INVALID_SOCKET;
    }

    CloseDataConnection();
    m_state = STATE_DISCONNECTED;
    WSACleanup();
}

BOOL CFTPClient::WhoAmI() {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    char response[BUFFER_SIZE];

    if (!SendCommand("WHOAMI\r\n", response, sizeof(response))) {
        return FALSE;
    }

    printf("%s", response);

    // 更新最后活动时间
    m_session.lastActiveTime = time(NULL);

    return TRUE;
}

BOOL CFTPClient::ListOnlineUsers() {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    char response[BUFFER_SIZE];

    if (!SendCommand("USERS\r\n", response, sizeof(response))) {
        return FALSE;
    }

    printf("%s", response);

    // 更新最后活动时间
    m_session.lastActiveTime = time(NULL);

    return TRUE;
}

BOOL CFTPClient::ValidateSession() {
    if (m_state < STATE_CONNECTED || !m_session.isValid) {
        return FALSE;
    }

    // 检查会话是否过期（例如，超过1小时）
    time_t now = time(NULL);
    if (now - m_session.lastActiveTime > 3600) {
        printf("Session expired\n");
        ClearSession();
        return FALSE;
    }

    // 尝试使用保存的会话Token重新认证
    // 注意：这需要服务器支持TOKEN认证，这里简化处理
    // 实际应该发送特殊的认证命令

    m_state = STATE_LOGGED_IN;
    m_session.lastActiveTime = now;

    return TRUE;
}

BOOL CFTPClient::SaveSession() {
    if (!m_session.isValid) {
        return FALSE;
    }

    char sessionData[1024];
    sprintf_s(sessionData, sizeof(sessionData),
        "username=%s\n"
        "token=%s\n"
        "loginTime=%lld\n"
        "lastActive=%lld\n",
        m_session.username,
        m_session.sessionToken,
        (long long)m_session.loginTime,
        (long long)m_session.lastActiveTime);

    return SaveToFile(m_configPath, sessionData, (int)strlen(sessionData));
}

BOOL CFTPClient::LoadSession() {
    char sessionData[1024] = { 0 };

    if (!LoadFromFile(m_configPath, sessionData, sizeof(sessionData))) {
        return FALSE;
    }

    // 解析会话数据
    char username[64] = { 0 };
    char token[TOKEN_LENGTH + 1] = { 0 };
    long long loginTime = 0, lastActive = 0;

    if (sscanf_s(sessionData,
        "username=%63s\n"
        "token=%32s\n"
        "loginTime=%lld\n"
        "lastActive=%lld\n",
        username, (unsigned)_countof(username),
        token, (unsigned)_countof(token),
        &loginTime, &lastActive) == 4) {

        strcpy_s(m_session.username, username);
        strcpy_s(m_session.sessionToken, token);
        m_session.loginTime = (time_t)loginTime;
        m_session.lastActiveTime = (time_t)lastActive;
        m_session.isValid = TRUE;

        return TRUE;
    }

    return FALSE;
}

void CFTPClient::ClearSession() {
    SecureZeroMemory(&m_session, sizeof(SessionInfo));
    m_session.isValid = FALSE;
}

BOOL CFTPClient::GetCurrentDirectory(char* dir, int size) {
    if (m_state < STATE_LOGGED_IN) {
        strcpy_s(dir, size, "Not logged in");
        return FALSE;
    }

    char response[BUFFER_SIZE];
    if (!SendCommand("PWD\r\n", response, sizeof(response))) {
        return FALSE;
    }

    // 解析PWD响应 "257 \"/current/directory\" ..."
    char* start = strchr(response, '"');
    if (start) {
        start++;
        char* end = strchr(start, '"');
        if (end) {
            int len = (int)(end - start);
            strncpy_s(dir, size, start, len);
            dir[len] = '\0';
            strcpy_s(m_currentDir, sizeof(m_currentDir), dir);

            // 更新最后活动时间
            m_session.lastActiveTime = time(NULL);

            return TRUE;
        }
    }

    return FALSE;
}

BOOL CFTPClient::ChangeDirectory(const char* path) {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    char command[256];
    sprintf_s(command, sizeof(command), "CWD %s\r\n", path);

    char response[BUFFER_SIZE];
    if (!SendCommand(command, response, sizeof(response))) {
        return FALSE;
    }

    printf("%s", response);

    if (strncmp(response, "250", 3) == 0) {
        GetCurrentDirectory(m_currentDir, sizeof(m_currentDir));

        // 更新最后活动时间
        m_session.lastActiveTime = time(NULL);

        return TRUE;
    }

    return FALSE;
}

BOOL CFTPClient::ListDirectory(const char* path) {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    // 建立数据连接
    if (!SetupDataConnection()) {
        return FALSE;
    }

    // 发送LIST命令
    char command[256];
    if (path && strlen(path) > 0) {
        sprintf_s(command, sizeof(command), "LIST %s\r\n", path);
    }
    else {
        strcpy_s(command, sizeof(command), "LIST\r\n");
    }

    char response[BUFFER_SIZE];
    if (!SendCommand(command, response, sizeof(response))) {
        CloseDataConnection();
        return FALSE;
    }

    printf("%s", response);

    if (strncmp(response, "150", 3) == 0 || strncmp(response, "125", 3) == 0) {
        // 接收目录列表
        char buffer[BUFFER_SIZE];
        int bytesReceived;

        printf("\nDirectory listing:\n");
        printf("------------------\n");

        while ((bytesReceived = recv(m_dataSocket, buffer, sizeof(buffer) - 1, 0)) > 0) {
            buffer[bytesReceived] = '\0';
            printf("%s", buffer);
        }

        printf("\n------------------\n");

        // 读取最终响应
        CloseDataConnection();
        ReadResponse(m_response, sizeof(m_response));
        printf("%s", m_response);

        // 更新最后活动时间
        m_session.lastActiveTime = time(NULL);

        return TRUE;
    }

    CloseDataConnection();
    return FALSE;
}

BOOL CFTPClient::DownloadFile(const char* remoteFile, const char* localFile) {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    // 建立数据连接
    if (!SetupDataConnection()) {
        return FALSE;
    }

    // 获取文件大小（可选）
    char command[256];
    sprintf_s(command, sizeof(command), "SIZE %s\r\n", remoteFile);
    char response[BUFFER_SIZE];
    DWORD fileSize = 0;

    if (SendCommand(command, response, sizeof(response)) && strncmp(response, "213", 3) == 0) {
        fileSize = atoi(response + 4);
    }

    // 发送RETR命令
    sprintf_s(command, sizeof(command), "RETR %s\r\n", remoteFile);
    if (!SendCommand(command, response, sizeof(response))) {
        CloseDataConnection();
        return FALSE;
    }

    printf("%s", response);

    if (strncmp(response, "150", 3) == 0 || strncmp(response, "125", 3) == 0) {
        // 打开本地文件
        FILE* local = NULL;
        if (fopen_s(&local, localFile, "wb") != 0 || local == NULL) {
            printf("Failed to create local file: %s\n", localFile);
            CloseDataConnection();
            return FALSE;
        }

        // 接收文件数据
        char buffer[BUFFER_SIZE];
        int bytesReceived;
        DWORD totalReceived = 0;

        printf("Downloading %s...\n", remoteFile);

        while ((bytesReceived = recv(m_dataSocket, buffer, sizeof(buffer), 0)) > 0) {
            fwrite(buffer, 1, bytesReceived, local);
            totalReceived += bytesReceived;

            if (fileSize > 0) {
                ShowProgress(totalReceived, fileSize);
            }
        }

        fclose(local);
        printf("\nDownload complete: %lu bytes\n", totalReceived);

        // 关闭数据连接并读取最终响应
        CloseDataConnection();
        ReadResponse(m_response, sizeof(m_response));
        printf("%s", m_response);

        // 更新最后活动时间
        m_session.lastActiveTime = time(NULL);

        return TRUE;
    }

    CloseDataConnection();
    return FALSE;
}

BOOL CFTPClient::UploadFile(const char* localFile, const char* remoteFile) {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    // 打开本地文件
    FILE* local = NULL;
    if (fopen_s(&local, localFile, "rb") != 0 || local == NULL) {
        printf("Failed to open local file: %s\n", localFile);
        return FALSE;
    }

    // 获取文件大小
    fseek(local, 0, SEEK_END);
    DWORD fileSize = ftell(local);
    fseek(local, 0, SEEK_SET);

    // 建立数据连接
    if (!SetupDataConnection()) {
        fclose(local);
        return FALSE;
    }

    // 发送STOR命令
    char command[256];
    sprintf_s(command, sizeof(command), "STOR %s\r\n", remoteFile);

    char response[BUFFER_SIZE];
    if (!SendCommand(command, response, sizeof(response))) {
        fclose(local);
        CloseDataConnection();
        return FALSE;
    }

    printf("%s", response);

    if (strncmp(response, "150", 3) == 0 || strncmp(response, "125", 3) == 0) {
        // 发送文件数据
        char buffer[BUFFER_SIZE];
        int bytesRead;
        DWORD totalSent = 0;

        printf("Uploading %s...\n", localFile);

        while ((bytesRead = (int)fread(buffer, 1, sizeof(buffer), local)) > 0) {
            int bytesSent = send(m_dataSocket, buffer, bytesRead, 0);
            if (bytesSent == SOCKET_ERROR) {
                printf("Send failed: %d\n", WSAGetLastError());
                break;
            }
            totalSent += bytesSent;

            ShowProgress(totalSent, fileSize);
        }

        fclose(local);
        printf("\nUpload complete: %lu bytes\n", totalSent);

        // 关闭数据连接并读取最终响应
        CloseDataConnection();
        ReadResponse(m_response, sizeof(m_response));
        printf("%s", m_response);

        // 更新最后活动时间
        m_session.lastActiveTime = time(NULL);

        return TRUE;
    }

    fclose(local);
    CloseDataConnection();
    return FALSE;
}

BOOL CFTPClient::DeleteFile(const char* filename) {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    char command[256];
    sprintf_s(command, sizeof(command), "DELE %s\r\n", filename);

    char response[BUFFER_SIZE];
    if (!SendCommand(command, response, sizeof(response))) {
        return FALSE;
    }

    printf("%s", response);

    // 更新最后活动时间
    m_session.lastActiveTime = time(NULL);

    return (strncmp(response, "250", 3) == 0);
}

BOOL CFTPClient::RenameFile(const char* oldName, const char* newName) {
    if (m_state < STATE_LOGGED_IN) {
        printf("Not logged in\n");
        return FALSE;
    }

    char command[256];
    char response[BUFFER_SIZE];

    // RNFR 命令
    sprintf_s(command, sizeof(command), "RNFR %s\r\n", oldName);
    if (!SendCommand(command, response, sizeof(response))) {
        return FALSE;
    }
    printf("%s", response);

    if (strncmp(response, "350", 3) != 0) {
        return FALSE;
    }

    // RNTO 命令
    sprintf_s(command, sizeof(command), "RNTO %s\r\n", newName);
    if (!SendCommand(command, response, sizeof(response))) {
        return FALSE;
    }

    printf("%s", response);

    // 更新最后活动时间
    m_session.lastActiveTime = time(NULL);

    return (strncmp(response, "250", 3) == 0);
}

void CFTPClient::SetTransferMode(TransferMode mode) {
    m_mode = mode;
    if (m_state == STATE_LOGGED_IN) {
        char command[16];
        char response[BUFFER_SIZE];

        if (mode == TRANSFER_BINARY) {
            strcpy_s(command, sizeof(command), "TYPE I\r\n");
        }
        else {
            strcpy_s(command, sizeof(command), "TYPE A\r\n");
        }

        SendCommand(command, response, sizeof(response));
    }
}

// 私有辅助函数
BOOL CFTPClient::SendCommand(const char* command, char* response, int responseSize) {
    if (m_controlSocket == INVALID_SOCKET) {
        return FALSE;
    }

    // 调试输出
    printf("Sending command: %s", command);

    // 发送命令
    int cmdLen = (int)strlen(command);
    if (send(m_controlSocket, command, cmdLen, 0) == SOCKET_ERROR) {
        printf("Send failed: %d\n", WSAGetLastError());
        return FALSE;
    }

    // 如果需要响应，读取响应
    if (response != NULL) {
        return ReadResponse(response, responseSize);
    }

    return TRUE;
}

BOOL CFTPClient::ReadResponse(char* buffer, int size) {
    memset(buffer, 0, size);

    int totalBytes = 0;
    int bytesReceived;
    BOOL complete = FALSE;

    // 设置接收超时
    DWORD timeout = 5000; // 5秒
    setsockopt(m_controlSocket, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));

    // FTP响应可能跨多个数据包，持续读取直到收到完整的响应行
    while (!complete && totalBytes < size - 1) {
        bytesReceived = recv(m_controlSocket, buffer + totalBytes, size - totalBytes - 1, 0);

        if (bytesReceived <= 0) {
            if (WSAGetLastError() == WSAETIMEDOUT) {
                // 超时，可能响应已经完整
                break;
            }
            return FALSE;
        }

        totalBytes += bytesReceived;
        buffer[totalBytes] = '\0';

        // 检查是否收到完整的响应（以\r\n结尾）
        char* end = strstr(buffer, "\r\n");
        if (end) {
            // 检查是否是多行响应的结尾
            if (totalBytes >= 4 && buffer[3] == ' ') {
                complete = TRUE;
            }
            else {
                // 对于多行响应，检查最后一行是否以空格开头
                char* lastLine = strrchr(buffer, '\n');
                if (lastLine && lastLine > buffer && *(lastLine - 1) == '\r') {
                    if (totalBytes >= 4 && isdigit(buffer[0]) && isdigit(buffer[1]) && isdigit(buffer[2])) {
                        if (lastLine - buffer >= 4 &&
                            lastLine[1] == buffer[0] &&
                            lastLine[2] == buffer[1] &&
                            lastLine[3] == buffer[2] &&
                            lastLine[4] == ' ') {
                            complete = TRUE;
                        }
                    }
                }
            }
        }
    }

    return TRUE;
}

BOOL CFTPClient::SetupDataConnection() {
    CloseDataConnection();

    if (m_passiveMode) {
        return EnterPassiveMode();
    }
    else {
        return EnterPortMode();
    }
}

void CFTPClient::CloseDataConnection() {
    if (m_dataSocket != INVALID_SOCKET) {
        closesocket(m_dataSocket);
        m_dataSocket = INVALID_SOCKET;
    }
}

BOOL CFTPClient::EnterPassiveMode() {
    char response[BUFFER_SIZE];

    // 发送PASV命令
    if (!SendCommand("PASV\r\n", response, sizeof(response))) {
        return FALSE;
    }

    printf("%s", response);

    if (strncmp(response, "227", 3) != 0) {
        return FALSE;
    }

    // 解析PASV响应，获取IP和端口
    char dataIp[64];
    int dataPort;

    if (!ParsePasvResponse(response, dataIp, &dataPort)) {
        printf("Failed to parse PASV response\n");
        return FALSE;
    }

    // 创建数据socket
    m_dataSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_dataSocket == INVALID_SOCKET) {
        printf("Data socket creation failed: %d\n", WSAGetLastError());
        return FALSE;
    }

    // 连接到数据端口
    sockaddr_in dataAddr;
    dataAddr.sin_family = AF_INET;
    dataAddr.sin_port = htons(dataPort);
    dataAddr.sin_addr.s_addr = inet_addr(dataIp);

    if (connect(m_dataSocket, (sockaddr*)&dataAddr, sizeof(dataAddr)) == SOCKET_ERROR) {
        printf("Data connection failed: %d\n", WSAGetLastError());
        closesocket(m_dataSocket);
        m_dataSocket = INVALID_SOCKET;
        return FALSE;
    }

    return TRUE;
}

BOOL CFTPClient::EnterPortMode() {
    // PORT模式实现（简化版）
    printf("PORT mode not fully implemented, using PASV mode instead\n");
    m_passiveMode = TRUE;
    return EnterPassiveMode();
}

BOOL CFTPClient::ParsePasvResponse(const char* response, char* ip, int* port) {
    // 解析格式: 227 Entering Passive Mode (h1,h2,h3,h4,p1,p2)
    const char* start = strchr(response, '(');
    const char* end = strchr(response, ')');

    if (!start || !end) {
        return FALSE;
    }

    start++;

    int h1, h2, h3, h4, p1, p2;
    if (sscanf_s(start, "%d,%d,%d,%d,%d,%d", &h1, &h2, &h3, &h4, &p1, &p2) != 6) {
        return FALSE;
    }

    sprintf_s(ip, 64, "%d.%d.%d.%d", h1, h2, h3, h4);
    *port = p1 * 256 + p2;

    return TRUE;
}

void CFTPClient::ShowProgress(DWORD current, DWORD total) {
    int percent = (int)((double)current / total * 100);
    printf("\rProgress: %d%% (%lu/%lu bytes)", percent, current, total);
}

void CFTPClient::GetConfigPath() {
    // 获取用户的AppData目录
    char appDataPath[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_APPDATA, NULL, 0, appDataPath))) {
        sprintf_s(m_configPath, sizeof(m_configPath), "%s\\FTPClient\\session.dat", appDataPath);

        // 创建目录
        char dirPath[MAX_PATH];
        strcpy_s(dirPath, appDataPath);
        strcat_s(dirPath, "\\FTPClient");
        CreateDirectoryA(dirPath, NULL);
    }
    else {
        // 回退到当前目录
        GetCurrentDirectoryA(MAX_PATH, m_configPath);
        strcat_s(m_configPath, "\\ftp_session.dat");
    }
}

BOOL CFTPClient::SaveToFile(const char* filename, const char* data, int size) {
    FILE* file = NULL;
    if (fopen_s(&file, filename, "wb") == 0 && file != NULL) {
        fwrite(data, 1, size, file);
        fclose(file);
        return TRUE;
    }
    return FALSE;
}

BOOL CFTPClient::LoadFromFile(const char* filename, char* data, int size) {
    FILE* file = NULL;
    if (fopen_s(&file, filename, "rb") == 0 && file != NULL) {
        size_t readSize = fread(data, 1, size - 1, file);
        data[readSize] = '\0';
        fclose(file);
        return TRUE;
    }
    return FALSE;
}

void CFTPClient::SecureZeroMemory(void* ptr, size_t size) {
    volatile char* p = (volatile char*)ptr;
    while (size--) {
        *p++ = 0;
    }
}