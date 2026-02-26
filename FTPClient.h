#ifndef FTP_CLIENT_H
#define FTP_CLIENT_H

#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS

#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <conio.h>
#include <time.h>

#pragma comment(lib, "ws2_32.lib")

#define BUFFER_SIZE 4096
#define DEFAULT_FTP_PORT 21
#define TOKEN_LENGTH 32
#define MAX_RETRY_COUNT 3

// 传输模式
enum TransferMode {
    TRANSFER_ASCII,
    TRANSFER_BINARY
};

// 连接状态
enum ConnectionState {
    STATE_DISCONNECTED,
    STATE_CONNECTED,
    STATE_LOGGED_IN
};

// 会话信息
struct SessionInfo {
    char username[64];
    char sessionToken[TOKEN_LENGTH + 1];
    time_t loginTime;
    time_t lastActiveTime;
    BOOL isValid;
};

// 用户信息
struct UserInfo {
    char username[64];
    char password[64];
    char email[128];
    char homeDir[MAX_PATH];
};

class CFTPClient {
private:
    SOCKET m_controlSocket;
    SOCKET m_dataSocket;
    sockaddr_in m_serverAddr;
    char m_response[BUFFER_SIZE];
    char m_currentDir[MAX_PATH];
    ConnectionState m_state;
    TransferMode m_mode;
    int m_dataPort;
    BOOL m_passiveMode;

    // 会话管理
    SessionInfo m_session;
    char m_sessionToken[TOKEN_LENGTH + 1];

    // 配置文件路径
    char m_configPath[MAX_PATH];

public:
    CFTPClient();
    ~CFTPClient();

    // 连接和登录
    BOOL Connect(const char* server, int port = DEFAULT_FTP_PORT);
    BOOL Login(const char* username, const char* password);
    BOOL Register(const char* username, const char* password, const char* email);
    BOOL Logout();
    void Disconnect();

    // 会话管理
    BOOL SaveSession();
    BOOL LoadSession();
    BOOL ValidateSession();
    void ClearSession();
    const char* GetSessionToken() { return m_session.sessionToken; }

    // 目录操作
    BOOL GetCurrentDirectory(char* dir, int size);
    BOOL ChangeDirectory(const char* path);
    BOOL ListDirectory(const char* path = NULL);

    // 文件操作
    BOOL DownloadFile(const char* remoteFile, const char* localFile);
    BOOL UploadFile(const char* localFile, const char* remoteFile);
    BOOL DeleteFile(const char* filename);
    BOOL RenameFile(const char* oldName, const char* newName);

    // 用户信息查询
    BOOL WhoAmI();
    BOOL ListOnlineUsers();

    // 传输模式设置
    void SetTransferMode(TransferMode mode);
    void SetPassiveMode(BOOL passive) { m_passiveMode = passive; }

    // 状态查询
    ConnectionState GetState() { return m_state; }
    const char* GetResponse() { return m_response; }
    const char* GetUsername() { return m_session.username; }
    BOOL IsLoggedIn() { return m_state == STATE_LOGGED_IN && m_session.isValid; }

private:
    BOOL SendCommand(const char* command, char* response, int responseSize);
    BOOL ReadResponse(char* buffer, int size);
    BOOL SetupDataConnection();
    void CloseDataConnection();
    BOOL EnterPassiveMode();
    BOOL EnterPortMode();
    BOOL ParsePasvResponse(const char* response, char* ip, int* port);
    void ShowProgress(DWORD current, DWORD total);

    // 辅助函数
    void GetConfigPath();
    BOOL SaveToFile(const char* filename, const char* data, int size);
    BOOL LoadFromFile(const char* filename, char* data, int size);
    void SecureZeroMemory(void* ptr, size_t size);
};

#endif