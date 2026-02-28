#include "signature_module.h"
#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <windows.h>
#include <wincrypt.h>
#include <commdlg.h>
#include <algorithm>
#include <direct.h>
#include <ctime>
#include <iomanip>

#pragma comment(lib, "crypt32.lib")

using namespace std;

namespace SignatureModule {

    // 签名文件结构
    struct SignatureFile {
        vector<unsigned char> signature;      // 数字签名
        size_t fileSize;                       // 原始文件大小
        string fileName;                        // 原始文件名
        string timestamp;                        // 签名时间戳
    };

    // Base64编码
    static string base64Encode(const vector<unsigned char>& data) {
        DWORD neededSize = 0;
        CryptBinaryToStringA(data.data(), data.size(),
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
            NULL, &neededSize);

        vector<char> base64(neededSize);
        CryptBinaryToStringA(data.data(), data.size(),
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
            base64.data(), &neededSize);

        return string(base64.data());
    }

    // Base64解码
    static vector<unsigned char> base64Decode(const string& base64) {
        DWORD neededSize = 0;
        CryptStringToBinaryA(base64.c_str(), base64.length(),
            CRYPT_STRING_BASE64, NULL, &neededSize,
            NULL, NULL);

        vector<unsigned char> data(neededSize);
        CryptStringToBinaryA(base64.c_str(), base64.length(),
            CRYPT_STRING_BASE64, data.data(), &neededSize,
            NULL, NULL);

        return data;
    }

    // 从PEM文件加载私钥 - 适配PRIVATEKEYBLOB格式
    static vector<unsigned char> loadPrivateKeyFromFile(const string& filename) {
        ifstream file(filename);
        if (!file) {
            cout << "Error: Cannot open private key file: " << filename << endl;
            return vector<unsigned char>();
        }

        string line;
        string base64Key;
        bool inKey = false;

        while (getline(file, line)) {
            if (line.find("-----BEGIN RSA PRIVATE KEY-----") != string::npos) {
                inKey = true;
                continue;
            }
            if (line.find("-----END RSA PRIVATE KEY-----") != string::npos) {
                break;
            }
            if (inKey && !line.empty()) {
                base64Key += line;
            }
        }

        file.close();

        if (base64Key.empty()) {
            cout << "Error: No key data found in file" << endl;
            return vector<unsigned char>();
        }

        // Base64解码得到PRIVATEKEYBLOB
        return base64Decode(base64Key);
    }

    // 获取当前时间戳
    static string getCurrentTimestamp() {
        time_t now = time(nullptr);
        tm ltm;
        localtime_s(&ltm, &now);

        char timestamp[64];
        strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", &ltm);
        return string(timestamp);
    }

    // 使用私钥对文件进行签名 - 适配PRIVATEKEYBLOB
    static vector<unsigned char> signFile(const vector<unsigned char>& privateKeyBlob,
        const vector<unsigned char>& fileData) {
        vector<unsigned char> signature;
        HCRYPTPROV hProv = 0;
        HCRYPTKEY hKey = 0;
        HCRYPTHASH hHash = 0;

        // 获取加密提供者句柄 - 使用与密钥生成相同的提供者
        if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            // 如果失败，尝试创建新的密钥容器
            if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_NEWKEYSET)) {
                cout << "Error: Failed to acquire crypto context" << endl;
                return signature;
            }
        }

        // 导入私钥 - 直接使用PRIVATEKEYBLOB
        if (!CryptImportKey(hProv, privateKeyBlob.data(), privateKeyBlob.size(), 0, 0, &hKey)) {
            DWORD err = GetLastError();
            cout << "Error: Failed to import private key. Error code: " << err << endl;

            // 尝试使用不同的提供者
            CryptReleaseContext(hProv, 0);

            if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_FULL, 0)) {
                cout << "Error: Failed to acquire alternate crypto context" << endl;
                return signature;
            }

            if (!CryptImportKey(hProv, privateKeyBlob.data(), privateKeyBlob.size(), 0, 0, &hKey)) {
                err = GetLastError();
                cout << "Error: Failed to import private key with alternate provider. Error code: " << err << endl;
                CryptReleaseContext(hProv, 0);
                return signature;
            }
        }

        // 创建哈希对象 - 使用SHA-256
        if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
            DWORD err = GetLastError();
            cout << "Error: Failed to create SHA-256 hash object. Error code: " << err << endl;

            // 尝试使用SHA-1
            if (!CryptCreateHash(hProv, CALG_SHA1, 0, 0, &hHash)) {
                err = GetLastError();
                cout << "Error: Failed to create SHA-1 hash object. Error code: " << err << endl;
                CryptDestroyKey(hKey);
                CryptReleaseContext(hProv, 0);
                return signature;
            }
            cout << "Using SHA-1 as fallback." << endl;
        }

        // 计算文件哈希
        if (!CryptHashData(hHash, fileData.data(), fileData.size(), 0)) {
            DWORD err = GetLastError();
            cout << "Error: Failed to hash data. Error code: " << err << endl;
            CryptDestroyHash(hHash);
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return signature;
        }

        // 获取签名大小
        DWORD signatureSize = 0;
        if (!CryptSignHashA(hHash, AT_SIGNATURE, NULL, 0, NULL, &signatureSize)) {
            DWORD err = GetLastError();
            cout << "Error: Failed to get signature size. Error code: " << err << endl;

            // 尝试使用AT_KEYEXCHANGE
            if (!CryptSignHashA(hHash, AT_KEYEXCHANGE, NULL, 0, NULL, &signatureSize)) {
                err = GetLastError();
                cout << "Error: Failed to get signature size with AT_KEYEXCHANGE. Error code: " << err << endl;
                CryptDestroyHash(hHash);
                CryptDestroyKey(hKey);
                CryptReleaseContext(hProv, 0);
                return signature;
            }
        }

        // 执行签名
        signature.resize(signatureSize);
        if (!CryptSignHashA(hHash, AT_SIGNATURE, NULL, 0, signature.data(), &signatureSize)) {
            DWORD err = GetLastError();
            cout << "Error: Failed to sign hash. Error code: " << err << endl;

            // 尝试使用AT_KEYEXCHANGE
            if (!CryptSignHashA(hHash, AT_KEYEXCHANGE, NULL, 0, signature.data(), &signatureSize)) {
                err = GetLastError();
                cout << "Error: Failed to sign hash with AT_KEYEXCHANGE. Error code: " << err << endl;
                CryptDestroyHash(hHash);
                CryptDestroyKey(hKey);
                CryptReleaseContext(hProv, 0);
                return vector<unsigned char>();
            }
        }

        signature.resize(signatureSize);

        // 清理
        CryptDestroyHash(hHash);
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);

        return signature;
    }

    // 保存签名文件
    static bool saveSignatureFile(const string& filename, const SignatureFile& sigFile) {
        ofstream file(filename, ios::binary);
        if (!file) {
            cout << "Error: Cannot create signature file!" << endl;
            return false;
        }

        try {
            // 写入文件头 "SIG1"
            char header[4] = { 'S', 'I', 'G', '1' };
            file.write(header, 4);

            // 写入文件名长度和文件名
            size_t nameLen = sigFile.fileName.size();
            file.write(reinterpret_cast<const char*>(&nameLen), sizeof(nameLen));
            file.write(sigFile.fileName.c_str(), nameLen);

            // 写入时间戳长度和时间戳
            size_t timeLen = sigFile.timestamp.size();
            file.write(reinterpret_cast<const char*>(&timeLen), sizeof(timeLen));
            file.write(sigFile.timestamp.c_str(), timeLen);

            // 写入原始文件大小
            file.write(reinterpret_cast<const char*>(&sigFile.fileSize), sizeof(sigFile.fileSize));

            // 写入签名大小和签名
            size_t sigSize = sigFile.signature.size();
            file.write(reinterpret_cast<const char*>(&sigSize), sizeof(sigSize));
            file.write(reinterpret_cast<const char*>(sigFile.signature.data()), sigSize);

            file.close();
            return true;

        }
        catch (const exception& e) {
            cout << "Error: Failed to save signature file: " << e.what() << endl;
            file.close();
            return false;
        }
    }

    // 选择文件对话框
    static string selectFileDialog(const string& title, const string& filter) {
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

    // 保存文件对话框
    static string saveFileDialog(const string& title, const string& filter, const string& defaultExt) {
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
    static string getFileName(const string& filepath) {
        size_t pos = filepath.find_last_of("\\/");
        if (pos != string::npos) {
            return filepath.substr(pos + 1);
        }
        return filepath;
    }

    // 显示当前目录
    static void showCurrentDirectory() {
        char buffer[FILENAME_MAX];
        _getcwd(buffer, FILENAME_MAX);
        cout << "\nCurrent directory: " << buffer << endl;
    }

    // 主函数 - 选项5的入口
    void run() {
        cout << "\n=== Digital Signature (Option 5) ===" << endl;
        cout << "This will create a digital signature for a file using a private key.\n" << endl;

        // 显示当前目录
        showCurrentDirectory();
        cout << endl;

        // 选择私钥文件
        cout << "Step 1: Please select the private key file (PEM format) for signing..." << endl;
        string privateKeyPath = selectFileDialog("Select Private Key File for Signing",
            "PEM Files\0*.pem\0All Files\0*.*\0");

        if (privateKeyPath.empty()) {
            cout << "No private key file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected private key: " << privateKeyPath << endl;

        // 加载私钥
        cout << "\nLoading private key..." << endl;
        vector<unsigned char> privateKeyBlob = loadPrivateKeyFromFile(privateKeyPath);
        if (privateKeyBlob.empty()) {
            cout << "Error: Failed to load private key!" << endl;
            return;
        }
        cout << "Private key loaded successfully. Size: " << privateKeyBlob.size() << " bytes" << endl;

        // 验证私钥blob头
        if (privateKeyBlob.size() > 12) {
            cout << "Private key blob type: " << (int)privateKeyBlob[0] << endl;
            cout << "Private key version: " << (int)privateKeyBlob[1] << endl;
            cout << "Private key algorithm: " << *((DWORD*)(&privateKeyBlob[8])) << endl;
        }

        // 选择要签名的文件
        cout << "\nStep 2: Please select the file to sign..." << endl;
        string inputFilePath = selectFileDialog("Select File to Sign", "All Files\0*.*\0");

        if (inputFilePath.empty()) {
            cout << "No file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected file: " << inputFilePath << endl;

        // 读取文件数据
        cout << "\nReading file data..." << endl;
        ifstream inputFile(inputFilePath, ios::binary | ios::ate);
        if (!inputFile) {
            cout << "Error: Cannot open input file!" << endl;
            return;
        }

        streampos fileSize = inputFile.tellg();
        inputFile.seekg(0, ios::beg);

        vector<unsigned char> fileData(fileSize);
        inputFile.read(reinterpret_cast<char*>(fileData.data()), fileSize);
        inputFile.close();

        cout << "File loaded. Size: " << fileSize << " bytes" << endl;

        // 对文件进行签名
        cout << "\nCreating digital signature with private key..." << endl;
        vector<unsigned char> signature = signFile(privateKeyBlob, fileData);

        if (signature.empty()) {
            cout << "Error: Failed to create digital signature!" << endl;
            cout << "\nTroubleshooting tips:" << endl;
            cout << "  1. Make sure you're using a private key generated by Option 2" << endl;
            cout << "  2. Try generating a new key pair using Option 2" << endl;
            cout << "  3. Check if the private key file is not corrupted" << endl;
            return;
        }
        cout << "Signature created successfully. Size: " << signature.size() << " bytes" << endl;

        // 创建签名文件
        SignatureFile sigFile;
        sigFile.fileName = getFileName(inputFilePath);
        sigFile.timestamp = getCurrentTimestamp();
        sigFile.fileSize = fileSize;
        sigFile.signature = signature;

        // 生成默认输出文件名
        string defaultOutput = inputFilePath + ".sig";
        cout << "\nDefault signature file: " << defaultOutput << endl;

        // 选择输出文件位置
        cout << "Step 3: Please select where to save the signature file..." << endl;
        string outputFilePath = saveFileDialog("Save Signature File As",
            "Signature Files\0*.sig\0All Files\0*.*\0",
            "sig");

        if (outputFilePath.empty()) {
            outputFilePath = defaultOutput;
            cout << "Using default path: " << outputFilePath << endl;
        }

        // 确保输出文件有正确的扩展名
        if (outputFilePath.find(".sig") == string::npos &&
            outputFilePath.find(".SIG") == string::npos) {
            outputFilePath += ".sig";
        }

        // 保存签名文件
        cout << "\nSaving signature file to: " << outputFilePath << endl;
        if (!saveSignatureFile(outputFilePath, sigFile)) {
            cout << "Error: Failed to save signature file!" << endl;
            return;
        }

        // 验证签名文件是否成功保存
        ifstream verifyFile(outputFilePath, ios::binary | ios::ate);
        if (!verifyFile) {
            cout << "Error: Cannot verify signature file!" << endl;
            return;
        }
        streampos savedSize = verifyFile.tellg();
        verifyFile.close();

        // 输出签名成功信息
        cout << "\n========================================" << endl;
        cout << "     Digital Signature Created Successfully!     " << endl;
        cout << "========================================" << endl;
        cout << "Original file: " << inputFilePath << endl;
        cout << "Original file size: " << fileSize << " bytes" << endl;
        cout << "Signature file saved to:" << endl;
        cout << "  " << outputFilePath << endl;
        cout << "Signature file size: " << savedSize << " bytes" << endl;

        cout << "\nSignature details:" << endl;
        cout << "  - File name: " << sigFile.fileName << endl;
        cout << "  - Signature time: " << sigFile.timestamp << endl;
        cout << "  - Signature algorithm: RSA with SHA-256" << endl;
        cout << "  - Signature size: " << signature.size() << " bytes" << endl;
        cout << "========================================" << endl;
    }
}