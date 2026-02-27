#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS

#include <iostream>
#include <string>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <fstream>
#include <sstream>
#include <vector>
#include <algorithm>
#include <windows.h>

#pragma comment(lib, "ws2_32.lib")

using namespace std;

#define BUFFER_SIZE 4096
#define FTP_PORT 21

class SimpleFtpClient {
private:
    SOCKET controlSocket;
    SOCKET dataSocket;
    string serverAddress;
    bool connected;
    bool loggedIn;

public:
    SimpleFtpClient() {
        controlSocket = INVALID_SOCKET;
        dataSocket = INVALID_SOCKET;
        connected = false;
        loggedIn = false;
    }

    ~SimpleFtpClient() {
        disconnect();
    }

    // 连接到服务器
    bool connect(const string& address) {
        serverAddress = address;

        // 解析地址和端口
        string ip = address;
        int port = FTP_PORT;

        size_t colonPos = address.find(':');
        if (colonPos != string::npos) {
            ip = address.substr(0, colonPos);
            port = stoi(address.substr(colonPos + 1));
        }

        // 创建socket
        controlSocket = socket(AF_INET, SOCK_STREAM, 0);
        if (controlSocket == INVALID_SOCKET) {
            cout << "Error: Cannot create socket" << endl;
            return false;
        }

        // 设置服务器地址
        sockaddr_in serverAddr;
        serverAddr.sin_family = AF_INET;
        serverAddr.sin_port = htons(port);

        if (inet_pton(AF_INET, ip.c_str(), &serverAddr.sin_addr) <= 0) {
            cout << "Error: Invalid address" << endl;
            return false;
        }

        // 连接服务器
        if (::connect(controlSocket, (sockaddr*)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR) {
            cout << "Error: Cannot connect to server" << endl;
            return false;
        }

        // 接收欢迎消息
        string response = receiveResponse();
        if (response.empty()) {
            cout << "Error: No response from server" << endl;
            return false;
        }

        cout << response << endl;
        connected = true;
        return true;
    }

    // 发送命令
    bool sendCommand(const string& cmd) {
        string command = cmd + "\r\n";
        int sent = send(controlSocket, command.c_str(), command.length(), 0);
        if (sent <= 0) {
            cout << "Error: Failed to send command" << endl;
            return false;
        }
        return true;
    }

    // 接收响应
    string receiveResponse() {
        char buffer[BUFFER_SIZE] = { 0 };
        string response;

        int bytesReceived = recv(controlSocket, buffer, BUFFER_SIZE - 1, 0);
        if (bytesReceived > 0) {
            buffer[bytesReceived] = '\0';
            response = buffer;

            // 移除末尾的\r\n
            size_t pos = response.find("\r\n");
            if (pos != string::npos) {
                response = response.substr(0, pos);
            }
        }

        return response;
    }

    // 执行FTP命令
    bool executeCommand(const string& commandLine) {
        if (!connected) {
            cout << "Not connected to server" << endl;
            return false;
        }

        // 解析命令
        string cmd = commandLine;
        string param = "";

        size_t spacePos = commandLine.find(' ');
        if (spacePos != string::npos) {
            cmd = commandLine.substr(0, spacePos);
            param = commandLine.substr(spacePos + 1);
        }

        // 转换为大写命令
        for (char& c : cmd) {
            c = toupper(c);
        }

        // 处理特殊命令
        if (cmd == "QUIT" || cmd == "EXIT" || cmd == "BYE") {
            sendCommand("QUIT");
            string response = receiveResponse();
            cout << response << endl;
            disconnect();
            return false; // 退出循环
        }

        if (cmd == "LS" || cmd == "DIR") {
            return listFiles(param);
        }

        if (cmd == "GET") {
            return downloadFile(param);
        }

        if (cmd == "PUT") {
            return uploadFile(param);
        }

        if (cmd == "HELP") {
            showHelp();
            return true;
        }

        // 发送普通FTP命令
        if (!sendCommand(commandLine)) {
            return true;
        }

        string response = receiveResponse();
        cout << response << endl;

        return true;
    }

    // 列出文件
    bool listFiles(const string& path) {
        // 设置数据连接
        if (!setupDataConnection()) {
            return false;
        }

        // 发送LIST命令
        string listCmd = "LIST";
        if (!path.empty()) {
            listCmd += " " + path;
        }

        if (!sendCommand(listCmd)) {
            cleanupDataSocket();
            return false;
        }

        string response = receiveResponse();
        cout << response << endl;

        // 接受数据连接
        SOCKET dataConn = acceptDataConnection();
        if (dataConn == INVALID_SOCKET) {
            cleanupDataSocket();
            return false;
        }

        // 接收数据
        char buffer[BUFFER_SIZE];
        int bytes;
        cout << "\n";
        while ((bytes = recv(dataConn, buffer, BUFFER_SIZE - 1, 0)) > 0) {
            buffer[bytes] = '\0';
            cout << buffer;
        }
        cout << "\n";

        closesocket(dataConn);
        cleanupDataSocket();

        // 接收完成响应
        response = receiveResponse();
        cout << response << endl;

        return true;
    }

    // 下载文件
    bool downloadFile(const string& filename) {
        if (filename.empty()) {
            cout << "Usage: get <filename>" << endl;
            return false;
        }

        // 设置数据连接
        if (!setupDataConnection()) {
            return false;
        }

        // 发送RETR命令
        if (!sendCommand("RETR " + filename)) {
            cleanupDataSocket();
            return false;
        }

        string response = receiveResponse();
        cout << response << endl;

        // 检查响应
        if (response.length() < 3 || response[0] != '1') {
            cleanupDataSocket();
            return false;
        }

        // 接受数据连接
        SOCKET dataConn = acceptDataConnection();
        if (dataConn == INVALID_SOCKET) {
            cleanupDataSocket();
            return false;
        }

        // 打开本地文件
        ofstream file(filename, ios::binary);
        if (!file) {
            cout << "Error: Cannot create file " << filename << endl;
            closesocket(dataConn);
            cleanupDataSocket();
            return false;
        }

        // 接收数据
        char buffer[BUFFER_SIZE];
        int bytes;
        int total = 0;
        cout << "Downloading..." << endl;

        while ((bytes = recv(dataConn, buffer, BUFFER_SIZE, 0)) > 0) {
            file.write(buffer, bytes);
            total += bytes;
            cout << "\rReceived: " << total << " bytes" << flush;
        }
        cout << "\nDownload complete" << endl;

        file.close();
        closesocket(dataConn);
        cleanupDataSocket();

        // 接收完成响应
        response = receiveResponse();
        cout << response << endl;

        return true;
    }

    // 上传文件
    bool uploadFile(const string& filename) {
        if (filename.empty()) {
            cout << "Usage: put <filename>" << endl;
            return false;
        }

        // 打开本地文件
        ifstream file(filename, ios::binary);
        if (!file) {
            cout << "Error: Cannot open file " << filename << endl;
            return false;
        }

        // 获取文件大小
        file.seekg(0, ios::end);
        streampos fileSize = file.tellg();
        file.seekg(0, ios::beg);

        // 设置数据连接
        if (!setupDataConnection()) {
            return false;
        }

        // 发送STOR命令
        if (!sendCommand("STOR " + filename)) {
            cleanupDataSocket();
            return false;
        }

        string response = receiveResponse();
        cout << response << endl;

        // 检查响应
        if (response.length() < 3 || response[0] != '1') {
            cleanupDataSocket();
            return false;
        }

        // 接受数据连接
        SOCKET dataConn = acceptDataConnection();
        if (dataConn == INVALID_SOCKET) {
            cleanupDataSocket();
            return false;
        }

        // 发送数据
        char buffer[BUFFER_SIZE];
        int total = 0;
        cout << "Uploading..." << endl;

        while (file.read(buffer, BUFFER_SIZE)) {
            int bytes = file.gcount();
            int sent = send(dataConn, buffer, bytes, 0);
            if (sent <= 0) break;
            total += sent;
            cout << "\rSent: " << total << " bytes" << flush;
        }

        // 发送最后一部分
        if (file.gcount() > 0) {
            send(dataConn, buffer, file.gcount(), 0);
            total += file.gcount();
        }
        cout << "\nUpload complete" << endl;

        file.close();
        closesocket(dataConn);
        cleanupDataSocket();

        // 接收完成响应
        response = receiveResponse();
        cout << response << endl;

        return true;
    }

    // 设置数据连接
    bool setupDataConnection() {
        // 创建数据socket
        dataSocket = socket(AF_INET, SOCK_STREAM, 0);
        if (dataSocket == INVALID_SOCKET) {
            cout << "Error: Cannot create data socket" << endl;
            return false;
        }

        // 绑定本地地址
        sockaddr_in localAddr;
        localAddr.sin_family = AF_INET;
        localAddr.sin_addr.s_addr = INADDR_ANY;
        localAddr.sin_port = 0; // 系统自动分配

        if (bind(dataSocket, (sockaddr*)&localAddr, sizeof(localAddr)) == SOCKET_ERROR) {
            cout << "Error: Cannot bind data socket" << endl;
            closesocket(dataSocket);
            dataSocket = INVALID_SOCKET;
            return false;
        }

        // 获取分配的端口
        int addrLen = sizeof(localAddr);
        getsockname(dataSocket, (sockaddr*)&localAddr, &addrLen);
        int port = ntohs(localAddr.sin_port);

        // 开始监听
        if (listen(dataSocket, 1) == SOCKET_ERROR) {
            cout << "Error: Cannot listen on data socket" << endl;
            closesocket(dataSocket);
            dataSocket = INVALID_SOCKET;
            return false;
        }

        // 获取本机IP
        char hostname[256];
        gethostname(hostname, sizeof(hostname));

        struct addrinfo hints, * res;
        memset(&hints, 0, sizeof hints);
        hints.ai_family = AF_INET;

        string localIp = "127.0.0.1";
        if (getaddrinfo(hostname, NULL, &hints, &res) == 0) {
            struct sockaddr_in* addr = (struct sockaddr_in*)res->ai_addr;
            char ipStr[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &(addr->sin_addr), ipStr, INET_ADDRSTRLEN);
            localIp = ipStr;
            freeaddrinfo(res);
        }

        // 发送PORT命令
        replace(localIp.begin(), localIp.end(), '.', ',');
        string portCmd = "PORT " + localIp + "," + to_string(port >> 8) + "," + to_string(port & 0xFF);

        if (!sendCommand(portCmd)) {
            closesocket(dataSocket);
            dataSocket = INVALID_SOCKET;
            return false;
        }

        string response = receiveResponse();
        cout << response << endl;

        if (response.length() < 3 || response[0] != '2') {
            closesocket(dataSocket);
            dataSocket = INVALID_SOCKET;
            return false;
        }

        return true;
    }

    // 接受数据连接
    SOCKET acceptDataConnection() {
        sockaddr_in clientAddr;
        int addrLen = sizeof(clientAddr);
        return accept(dataSocket, (sockaddr*)&clientAddr, &addrLen);
    }

    // 清理数据socket
    void cleanupDataSocket() {
        if (dataSocket != INVALID_SOCKET) {
            closesocket(dataSocket);
            dataSocket = INVALID_SOCKET;
        }
    }

    // 断开连接
    void disconnect() {
        if (controlSocket != INVALID_SOCKET) {
            closesocket(controlSocket);
            controlSocket = INVALID_SOCKET;
        }
        cleanupDataSocket();
        connected = false;
        loggedIn = false;
    }

    // 显示帮助
    void showHelp() {
        cout << "\nAvailable commands:" << endl;
        cout << "  USER username    - Specify username" << endl;
        cout << "  PASS password    - Specify password" << endl;
        cout << "  PWD              - Print working directory" << endl;
        cout << "  CWD path         - Change directory" << endl;
        cout << "  CDUP             - Change to parent directory" << endl;
        cout << "  LIST [path]      - List files" << endl;
        cout << "  LS [path]        - List files (alias)" << endl;
        cout << "  DIR [path]       - List files (alias)" << endl;
        cout << "  GET filename     - Download file" << endl;
        cout << "  PUT filename     - Upload file" << endl;
        cout << "  MKDIR dirname    - Make directory" << endl;
        cout << "  RMDIR dirname    - Remove directory" << endl;
        cout << "  DELETE filename  - Delete file" << endl;
        cout << "  TYPE type        - Set transfer type (A/I)" << endl;
        cout << "  SYST             - Show system type" << endl;
        cout << "  HELP             - Show this help" << endl;
        cout << "  QUIT/EXIT/BYE    - Exit client" << endl;
        cout << "\nNote: You can also send any raw FTP command" << endl;
    }
};

void runFtpClient() {
    // 初始化Winsock
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        cout << "Failed to initialize Winsock" << endl;
        return;
    }

    cout << "========================================" << endl;
    cout << "Simple FTP Client" << endl;
    cout << "========================================" << endl;

    SimpleFtpClient client;
    string input;

    // 获取服务器地址
    cout << "\nEnter server address [ip:port or hostname]: ";
    getline(cin, input);

    if (input.empty()) {
        cout << "No server specified. Using localhost:21" << endl;
        input = "127.0.0.1:21";
    }

    // 连接服务器
    if (!client.connect(input)) {
        cout << "Failed to connect to server" << endl;
        WSACleanup();
        return;
    }

    cout << "\nConnected to " << input << endl;
    cout << "Type HELP for available commands" << endl;
    cout << "Type QUIT to return to main menu" << endl;
    cout << "----------------------------------------" << endl;

    // 命令循环
    while (true) {
        cout << "ftp> ";
        getline(cin, input);

        if (input.empty()) continue;

        // 执行命令
        bool shouldContinue = client.executeCommand(input);
        if (!shouldContinue) {
            break;
        }
    }

    cout << "\nFTP session ended. Returning to main menu..." << endl;
    WSACleanup();
}