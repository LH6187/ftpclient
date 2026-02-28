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
#include <commdlg.h>  // 添加文件对话框头文件

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "comdlg32.lib")  // 添加comdlg32库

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

    // 登录
    bool login(const string& username, const string& password) {
        if (!sendCommand("USER " + username)) {
            return false;
        }
        string response = receiveResponse();
        cout << response << endl;

        if (!sendCommand("PASS " + password)) {
            return false;
        }
        response = receiveResponse();
        cout << response << endl;

        if (response.substr(0, 3) == "230") {
            loggedIn = true;
            return true;
        }
        return false;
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

    // 切换目录
    bool changeDirectory(const string& path) {
        if (!sendCommand("CWD " + path)) {
            return false;
        }
        string response = receiveResponse();
        return (response.substr(0, 3) == "250");
    }

    // 创建目录
    bool makeDirectory(const string& path) {
        if (!sendCommand("MKD " + path)) {
            return false;
        }
        string response = receiveResponse();
        return (response.substr(0, 3) == "257");
    }

    // 列出文件
    bool listFiles(const string& path = "") {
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
        while ((bytes = recv(dataConn, buffer, BUFFER_SIZE - 1, 0)) > 0) {
            buffer[bytes] = '\0';
            cout << buffer;
        }

        closesocket(dataConn);
        cleanupDataSocket();

        // 接收完成响应
        response = receiveResponse();
        cout << response << endl;

        return true;
    }

    // 下载文件
    bool downloadFile(const string& remoteFile, const string& localFile) {
        // 设置数据连接
        if (!setupDataConnection()) {
            return false;
        }

        // 发送RETR命令
        if (!sendCommand("RETR " + remoteFile)) {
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
        ofstream file(localFile, ios::binary);
        if (!file) {
            cout << "Error: Cannot create file " << localFile << endl;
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
    bool uploadFile(const string& localFile, const string& remoteFile) {
        // 打开本地文件
        ifstream file(localFile, ios::binary);
        if (!file) {
            cout << "Error: Cannot open file " << localFile << endl;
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
        if (!sendCommand("STOR " + remoteFile)) {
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

    // 检查是否已连接
    bool isConnected() {
        return connected;
    }

    // 检查是否已登录
    bool isLoggedIn() {
        return loggedIn;
    }
};

// 文件选择对话框函数
string selectFileDialog(const string& title, const string& filter) {
    OPENFILENAMEA ofn;
    char fileName[MAX_PATH] = "";

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = fileName;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameA(&ofn)) {
        return string(fileName);
    }
    return "";
}

// 保存文件对话框函数
string saveFileDialog(const string& title, const string& filter, const string& defaultExt) {
    OPENFILENAMEA ofn;
    char fileName[MAX_PATH] = "";

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = fileName;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title.c_str();
    ofn.lpstrDefExt = defaultExt.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetSaveFileNameA(&ofn)) {
        return string(fileName);
    }
    return "";
}

// 获取文件名（不含路径）
string getFileNameFromPath(const string& filepath) {
    size_t pos = filepath.find_last_of("\\/");
    if (pos != string::npos) {
        return filepath.substr(pos + 1);
    }
    return filepath;
}

// 显示FTP子菜单
void showFtpSubMenu() {
    cout << "\n=== FTP File Transfer Menu ===" << endl;
    cout << "  a. Upload Public Key (to /PublicKey)" << endl;
    cout << "  b. Upload File (to /Upload)" << endl;
    cout << "  c. Download File (from /Upload)" << endl;
    cout << "  d. Download Public Key (from /PublicKey)" << endl;
    cout << "  q. Quit FTP Client" << endl;
    cout << "===============================" << endl;
    cout << "Select an option: ";
}

// 修改后的runFtpClient函数 - 移除了自动显示目录内容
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

    cout << "\n✅ Connected to " << input << endl;

    // 自动登录（使用匿名或默认凭据）
    cout << "Logging in..." << endl;
    if (!client.login("anonymous", "anonymous@example.com")) {
        cout << "⚠️ Warning: Anonymous login failed. You may need to login manually." << endl;
    }
    else {
        cout << "✅ Login successful" << endl;
    }

    // 创建必要的目录（如果不存在）- 静默创建，不显示输出
    client.makeDirectory("/PublicKey");
    client.makeDirectory("/Upload");

    // 子命令循环
    while (true) {
        showFtpSubMenu();

        string option;
        getline(cin, option);

        if (option.empty()) continue;

        // 转换为小写
        for (char& c : option) {
            c = tolower(c);
        }

        if (option == "q" || option == "quit" || option == "exit") {
            client.sendCommand("QUIT");
            string response = client.receiveResponse();
            cout << response << endl;
            break;
        }
        else if (option == "a") {
            // 上传公钥到/PublicKey
            cout << "\n=== Upload Public Key ===" << endl;

            // 切换到/PublicKey目录
            cout << "Switching to /PublicKey directory..." << endl;
            if (!client.changeDirectory("/PublicKey")) {
                cout << "❌ Error: Failed to change to /PublicKey directory" << endl;
                continue;
            }

            // 选择公钥文件
            string localFile = selectFileDialog("Select Public Key File to Upload",
                "PEM Files\0*.pem\0All Files\0*.*\0");

            if (localFile.empty()) {
                cout << "No file selected. Operation cancelled." << endl;
                continue;
            }

            string remoteFile = getFileNameFromPath(localFile);
            cout << "Uploading " << remoteFile << " to /PublicKey..." << endl;

            if (client.uploadFile(localFile, remoteFile)) {
                cout << "✅ Public key uploaded successfully!" << endl;
            }
            else {
                cout << "❌ Failed to upload public key!" << endl;
            }
        }
        else if (option == "b") {
            // 上传文件到/Upload
            cout << "\n=== Upload File ===" << endl;

            // 切换到/Upload目录
            cout << "Switching to /Upload directory..." << endl;
            if (!client.changeDirectory("/Upload")) {
                cout << "❌ Error: Failed to change to /Upload directory" << endl;
                continue;
            }

            // 选择要上传的文件
            string localFile = selectFileDialog("Select File to Upload", "All Files\0*.*\0");

            if (localFile.empty()) {
                cout << "No file selected. Operation cancelled." << endl;
                continue;
            }

            string remoteFile = getFileNameFromPath(localFile);
            cout << "Uploading " << remoteFile << " to /Upload..." << endl;

            if (client.uploadFile(localFile, remoteFile)) {
                cout << "✅ File uploaded successfully!" << endl;
            }
            else {
                cout << "❌ Failed to upload file!" << endl;
            }
        }
        else if (option == "c") {
            // 从/Upload下载文件
            cout << "\n=== Download File ===" << endl;

            // 切换到/Upload目录
            cout << "Switching to /Upload directory..." << endl;
            if (!client.changeDirectory("/Upload")) {
                cout << "❌ Error: Failed to change to /Upload directory" << endl;
                continue;
            }

            // 获取文件列表
            cout << "\nFetching available files..." << endl;

            // 设置数据连接获取文件列表
            if (!client.setupDataConnection()) {
                cout << "❌ Error: Cannot setup data connection for listing" << endl;
                continue;
            }

            // 发送LIST命令
            if (!client.sendCommand("LIST")) {
                client.cleanupDataSocket();
                cout << "❌ Error: Failed to send LIST command" << endl;
                continue;
            }

            string response = client.receiveResponse();
            cout << response << endl;

            // 接受数据连接
            SOCKET dataConn = client.acceptDataConnection();
            if (dataConn == INVALID_SOCKET) {
                client.cleanupDataSocket();
                cout << "❌ Error: Cannot accept data connection" << endl;
                continue;
            }

            // 接收文件列表数据并解析文件名
            char buffer[BUFFER_SIZE];
            int bytes;
            string listData;
            vector<string> fileList;

            while ((bytes = recv(dataConn, buffer, BUFFER_SIZE - 1, 0)) > 0) {
                buffer[bytes] = '\0';
                listData += buffer;
            }

            closesocket(dataConn);
            client.cleanupDataSocket();

            // 接收完成响应
            response = client.receiveResponse();
            cout << response << endl;

            // 解析文件名
            istringstream iss(listData);
            string line;
            while (getline(iss, line)) {
                if (!line.empty()) {
                    // 简单解析：取最后一个空格后的内容作为文件名
                    size_t lastSpace = line.find_last_of(' ');
                    if (lastSpace != string::npos) {
                        string fileName = line.substr(lastSpace + 1);
                        // 去除可能的回车符
                        fileName.erase(remove(fileName.begin(), fileName.end(), '\r'), fileName.end());
                        fileName.erase(remove(fileName.begin(), fileName.end(), '\n'), fileName.end());

                        // 排除当前目录和父目录
                        if (!fileName.empty() && fileName != "." && fileName != "..") {
                            fileList.push_back(fileName);
                        }
                    }
                }
            }

            if (fileList.empty()) {
                cout << "\n❌ No files available for download in /Upload directory." << endl;
                continue;
            }

            // 创建模拟的文件选择对话框
            cout << "\n========================================" << endl;
            cout << "        File Selection Dialog           " << endl;
            cout << "========================================" << endl;
            cout << "Files available in /Upload directory:" << endl;
            cout << "----------------------------------------" << endl;

            // 显示文件列表，每行一个，带编号
            for (size_t i = 0; i < fileList.size(); i++) {
                cout << "  [" << (i + 1) << "] " << fileList[i] << endl;
            }

            cout << "----------------------------------------" << endl;
            cout << "  [0] Cancel" << endl;
            cout << "========================================" << endl;

            // 让用户选择文件
            cout << "\nPlease select a file to download (enter number 1-" << fileList.size() << "): ";
            string choice;
            getline(cin, choice);

            int fileIndex = -1;
            try {
                fileIndex = stoi(choice);
            }
            catch (...) {
                fileIndex = -1;
            }

            if (fileIndex == 0) {
                cout << "Download cancelled." << endl;
                continue;
            }

            if (fileIndex < 1 || fileIndex >(int)fileList.size()) {
                cout << "❌ Invalid selection! Please try again." << endl;
                continue;
            }

            string remoteFile = fileList[fileIndex - 1];
            cout << "\n✅ Selected file: " << remoteFile << endl;

            // 选择保存位置
            cout << "\nPlease choose where to save the file..." << endl;
            string localFile = saveFileDialog("Save File As", "All Files\0*.*\0", "");

            if (localFile.empty()) {
                // 如果用户取消对话框，使用当前目录下的文件名
                localFile = ".\\" + remoteFile;
                cout << "Using default path: " << localFile << endl;
            }

            cout << "\nDownloading " << remoteFile << " from /Upload..." << endl;

            if (client.downloadFile(remoteFile, localFile)) {
                cout << "✅ File downloaded successfully!" << endl;
                cout << "   Saved to: " << localFile << endl;
            }
            else {
                cout << "❌ Failed to download file!" << endl;
            }
        }
        else if (option == "d") {
            // 从/PublicKey下载公钥
            cout << "\n=== Download Public Key ===" << endl;

            // 切换到/PublicKey目录
            cout << "Switching to /PublicKey directory..." << endl;
            if (!client.changeDirectory("/PublicKey")) {
                cout << "❌ Error: Failed to change to /PublicKey directory" << endl;
                continue;
            }

            // 获取文件列表
            cout << "\nFetching available public keys..." << endl;

            // 设置数据连接获取文件列表
            if (!client.setupDataConnection()) {
                cout << "❌ Error: Cannot setup data connection for listing" << endl;
                continue;
            }

            // 发送LIST命令
            if (!client.sendCommand("LIST")) {
                client.cleanupDataSocket();
                cout << "❌ Error: Failed to send LIST command" << endl;
                continue;
            }

            string response = client.receiveResponse();
            cout << response << endl;

            // 接受数据连接
            SOCKET dataConn = client.acceptDataConnection();
            if (dataConn == INVALID_SOCKET) {
                client.cleanupDataSocket();
                cout << "❌ Error: Cannot accept data connection" << endl;
                continue;
            }

            // 接收文件列表数据并解析文件名
            char buffer[BUFFER_SIZE];
            int bytes;
            string listData;
            vector<string> fileList;

            while ((bytes = recv(dataConn, buffer, BUFFER_SIZE - 1, 0)) > 0) {
                buffer[bytes] = '\0';
                listData += buffer;
            }

            closesocket(dataConn);
            client.cleanupDataSocket();

            // 接收完成响应
            response = client.receiveResponse();
            cout << response << endl;

            // 解析文件名
            istringstream iss(listData);
            string line;
            while (getline(iss, line)) {
                if (!line.empty()) {
                    // 简单解析：取最后一个空格后的内容作为文件名
                    size_t lastSpace = line.find_last_of(' ');
                    if (lastSpace != string::npos) {
                        string fileName = line.substr(lastSpace + 1);
                        // 去除可能的回车符
                        fileName.erase(remove(fileName.begin(), fileName.end(), '\r'), fileName.end());
                        fileName.erase(remove(fileName.begin(), fileName.end(), '\n'), fileName.end());

                        // 排除当前目录和父目录
                        if (!fileName.empty() && fileName != "." && fileName != "..") {
                            fileList.push_back(fileName);
                        }
                    }
                }
            }

            if (fileList.empty()) {
                cout << "\n❌ No public keys available for download in /PublicKey directory." << endl;
                continue;
            }

            // 创建模拟的文件选择对话框
            cout << "\n========================================" << endl;
            cout << "     Public Key Selection Dialog        " << endl;
            cout << "========================================" << endl;
            cout << "Public keys available in /PublicKey directory:" << endl;
            cout << "----------------------------------------" << endl;

            // 显示文件列表，每行一个，带编号
            for (size_t i = 0; i < fileList.size(); i++) {
                cout << "  [" << (i + 1) << "] " << fileList[i] << endl;
            }

            cout << "----------------------------------------" << endl;
            cout << "  [0] Cancel" << endl;
            cout << "========================================" << endl;

            // 让用户选择文件
            cout << "\nPlease select a public key to download (enter number 1-" << fileList.size() << "): ";
            string choice;
            getline(cin, choice);

            int fileIndex = -1;
            try {
                fileIndex = stoi(choice);
            }
            catch (...) {
                fileIndex = -1;
            }

            if (fileIndex == 0) {
                cout << "Download cancelled." << endl;
                continue;
            }

            if (fileIndex < 1 || fileIndex >(int)fileList.size()) {
                cout << "❌ Invalid selection! Please try again." << endl;
                continue;
            }

            string remoteFile = fileList[fileIndex - 1];
            cout << "\n✅ Selected public key: " << remoteFile << endl;

            // 选择保存位置
            cout << "\nPlease choose where to save the public key..." << endl;
            string localFile = saveFileDialog("Save Public Key As",
                "PEM Files\0*.pem\0All Files\0*.*\0",
                "pem");

            if (localFile.empty()) {
                // 如果用户取消对话框，使用当前目录下的文件名
                localFile = ".\\" + remoteFile;
                cout << "Using default path: " << localFile << endl;
            }

            cout << "\nDownloading " << remoteFile << " from /PublicKey..." << endl;

            if (client.downloadFile(remoteFile, localFile)) {
                cout << "✅ Public key downloaded successfully!" << endl;
                cout << "   Saved to: " << localFile << endl;
            }
            else {
                cout << "❌ Failed to download public key!" << endl;
            }
        }
        else {
            cout << "Invalid option! Please select a, b, c, d, or q." << endl;
        }
    }

    client.disconnect();
    cout << "\nFTP session ended. Returning to main menu..." << endl;
    WSACleanup();
}