#include "verify_module.h"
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

namespace VerifyModule {

    // 签名文件结构（与签名模块保持一致）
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

    // 从PEM文件加载公钥
    static vector<unsigned char> loadPublicKeyFromFile(const string& filename) {
        ifstream file(filename);
        if (!file) {
            cout << "Error: Cannot open public key file: " << filename << endl;
            return vector<unsigned char>();
        }

        string line;
        string base64Key;
        bool inKey = false;

        while (getline(file, line)) {
            if (line.find("-----BEGIN PUBLIC KEY-----") != string::npos) {
                inKey = true;
                continue;
            }
            if (line.find("-----END PUBLIC KEY-----") != string::npos) {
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

        return base64Decode(base64Key);
    }

    // 从签名文件加载信息 - 修复版本
    static bool loadSignatureFile(const string& filename, SignatureFile& sigFile, vector<unsigned char>& fileData) {
        ifstream file(filename, ios::binary);
        if (!file) {
            cout << "Error: Cannot open signature file: " << filename << endl;
            return false;
        }

        try {
            // 读取文件头
            char header[4];
            file.read(header, 4);
            if (header[0] != 'S' || header[1] != 'I' || header[2] != 'G' || header[3] != '1') {
                cout << "Error: Invalid signature file format!" << endl;
                file.close();
                return false;
            }

            // 读取文件名长度和文件名
            size_t nameLen;
            file.read(reinterpret_cast<char*>(&nameLen), sizeof(nameLen));
            vector<char> fileNameBuf(nameLen + 1, 0);
            file.read(fileNameBuf.data(), nameLen);
            sigFile.fileName = string(fileNameBuf.data());

            // 读取时间戳长度和时间戳
            size_t timeLen;
            file.read(reinterpret_cast<char*>(&timeLen), sizeof(timeLen));
            vector<char> timeStampBuf(timeLen + 1, 0);
            file.read(timeStampBuf.data(), timeLen);
            sigFile.timestamp = string(timeStampBuf.data());

            // 读取原始文件大小
            file.read(reinterpret_cast<char*>(&sigFile.fileSize), sizeof(sigFile.fileSize));

            // 读取签名大小和签名
            size_t sigSize;
            file.read(reinterpret_cast<char*>(&sigSize), sizeof(sigSize));
            sigFile.signature.resize(sigSize);
            file.read(reinterpret_cast<char*>(sigFile.signature.data()), sigSize);

            // 注意：签名文件中可能不包含原始文件数据
            // 这里我们只读取签名信息，不读取文件数据
            fileData.clear();

            cout << "Signature file loaded. Signature size: " << sigSize << " bytes" << endl;
            cout << "Note: Original file data is not included in the signature file." << endl;

            file.close();
            return true;

        }
        catch (const exception& e) {
            cout << "Error: Failed to read signature file: " << e.what() << endl;
            file.close();
            return false;
        }
    }

    // 验证签名 - 修复版本
    static bool verifySignature(const vector<unsigned char>& publicKeyBlob,
        const vector<unsigned char>& fileData,
        const vector<unsigned char>& signature) {
        HCRYPTPROV hProv = 0;
        HCRYPTKEY hKey = 0;
        HCRYPTHASH hHash = 0;
        bool result = false;

        // 获取加密提供者句柄
        if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_NEWKEYSET)) {
                cout << "Error: Failed to acquire crypto context" << endl;
                return false;
            }
        }

        // 导入公钥
        if (!CryptImportKey(hProv, publicKeyBlob.data(), publicKeyBlob.size(), 0, 0, &hKey)) {
            DWORD err = GetLastError();
            cout << "Error: Failed to import public key. Error code: " << err << endl;
            CryptReleaseContext(hProv, 0);
            return false;
        }

        // 创建哈希对象 - 使用SHA-256
        if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
            DWORD err = GetLastError();
            cout << "Error: Failed to create SHA-256 hash object. Error code: " << err << endl;
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return false;
        }

        // 计算文件哈希
        if (!CryptHashData(hHash, fileData.data(), fileData.size(), 0)) {
            DWORD err = GetLastError();
            cout << "Error: Failed to hash data. Error code: " << err << endl;
            CryptDestroyHash(hHash);
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return false;
        }

        // 验证签名 - 注意：需要与签名时使用相同的算法和填充
        if (!CryptVerifySignatureA(hHash, signature.data(), signature.size(), hKey, NULL, 0)) {
            DWORD err = GetLastError();
            if (err == NTE_BAD_SIGNATURE) {
                cout << "Signature is invalid!" << endl;

                // 显示更多调试信息
                cout << "Debug info:" << endl;
                cout << "  - File size: " << fileData.size() << " bytes" << endl;
                cout << "  - Signature size: " << signature.size() << " bytes" << endl;

                // 尝试获取密钥信息
                DWORD keySize = 0;
                DWORD keySizeParam = sizeof(keySize);
                if (CryptGetKeyParam(hKey, KP_KEYLEN, (BYTE*)&keySize, &keySizeParam, 0)) {
                    cout << "  - Key size: " << keySize << " bits" << endl;
                }
            }
            else {
                cout << "Error: Failed to verify signature. Error code: " << err << endl;
            }
            result = false;
        }
        else {
            cout << "Signature verification successful!" << endl;
            result = true;
        }

        // 清理
        CryptDestroyHash(hHash);
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);

        return result;
    }

    // 选择文件对话框 - 修复过滤器
    static string selectFileDialog(const string& title, const string& filter) {
        OPENFILENAMEA ofn;
        char fileName[MAX_PATH] = "";

        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = NULL;

        // 使用更宽松的过滤器，默认显示所有文件
        string filterStr = "All Files\0*.*\0Signature Files\0*.sig\0\0";
        ofn.lpstrFilter = filterStr.c_str();

        ofn.lpstrFile = fileName;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrTitle = title.c_str();
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

        if (GetOpenFileNameA(&ofn)) {
            return string(fileName);
        }
        return "";
    }

    // 计算文件哈希值（用于显示）
    static string calculateFileHashString(const vector<unsigned char>& fileData) {
        if (fileData.empty()) {
            return "No file data available";
        }

        vector<unsigned char> hash(32);
        HCRYPTPROV hProv = 0;
        HCRYPTHASH hHash = 0;

        vector<char> result(64, 0);

        if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            return "Failed to calculate hash";
        }

        if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
            CryptReleaseContext(hProv, 0);
            return "Failed to calculate hash";
        }

        if (!CryptHashData(hHash, fileData.data(), fileData.size(), 0)) {
            CryptDestroyHash(hHash);
            CryptReleaseContext(hProv, 0);
            return "Failed to calculate hash";
        }

        DWORD hashSize = hash.size();
        if (!CryptGetHashParam(hHash, HP_HASHVAL, hash.data(), &hashSize, 0)) {
            CryptDestroyHash(hHash);
            CryptReleaseContext(hProv, 0);
            return "Failed to calculate hash";
        }

        CryptDestroyHash(hHash);
        CryptReleaseContext(hProv, 0);

        int pos = 0;
        for (int i = 0; i < 8 && i < (int)hash.size(); i++) {
            sprintf_s(&result[pos], result.size() - pos, "%02x", hash[i]);
            pos += 2;
        }

        if (pos < (int)result.size() - 4) {
            strcpy_s(&result[pos], result.size() - pos, "...");
        }

        return string(result.data());
    }

    // 显示当前目录
    static void showCurrentDirectory() {
        char buffer[FILENAME_MAX];
        if (_getcwd(buffer, FILENAME_MAX)) {
            cout << "\nCurrent directory: " << buffer << endl;
        }
    }

    // 主函数 - 选项6的入口
    void run() {
        cout << "\n=== Signature Verification (Option 6) ===" << endl;
        cout << "This will verify a digital signature using a public key.\n" << endl;

        // 显示当前目录
        showCurrentDirectory();
        cout << endl;

        // 选择公钥文件
        cout << "Step 1: Please select the public key file (PEM format) for verification..." << endl;
        string publicKeyPath = selectFileDialog("Select Public Key File for Verification",
            "PEM Files\0*.pem\0All Files\0*.*\0");

        if (publicKeyPath.empty()) {
            cout << "No public key file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected public key: " << publicKeyPath << endl;

        // 加载公钥
        cout << "\nLoading public key..." << endl;
        vector<unsigned char> publicKeyBlob = loadPublicKeyFromFile(publicKeyPath);
        if (publicKeyBlob.empty()) {
            cout << "Error: Failed to load public key!" << endl;
            return;
        }
        cout << "Public key loaded successfully. Size: " << publicKeyBlob.size() << " bytes" << endl;

        // 选择签名文件
        cout << "\nStep 2: Please select the signature file (*.sig) to verify..." << endl;
        cout << "Note: The dialog will show all files. Look for files with .sig extension." << endl;

        string signaturePath = selectFileDialog("Select Signature File", "All Files\0*.*\0Signature Files\0*.sig\0\0");

        if (signaturePath.empty()) {
            cout << "No signature file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected signature file: " << signaturePath << endl;

        // 加载签名文件
        cout << "\nLoading signature file..." << endl;
        SignatureFile sigFile;
        vector<unsigned char> fileData;

        if (!loadSignatureFile(signaturePath, sigFile, fileData)) {
            cout << "Error: Failed to load signature file!" << endl;
            return;
        }

        cout << "Signature file loaded successfully:" << endl;
        cout << "  - Original file name: " << sigFile.fileName << endl;
        cout << "  - Signature time: " << sigFile.timestamp << endl;
        cout << "  - Signature size: " << sigFile.signature.size() << " bytes" << endl;

        // 选择原始文件进行验证
        cout << "\nStep 3: Please select the original file to verify..." << endl;
        string originalFilePath = selectFileDialog("Select Original File to Verify", "All Files\0*.*\0");

        if (originalFilePath.empty()) {
            cout << "No original file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected original file: " << originalFilePath << endl;

        // 读取原始文件数据
        cout << "\nReading original file data..." << endl;
        ifstream originalFile(originalFilePath, ios::binary | ios::ate);
        if (!originalFile) {
            cout << "Error: Cannot open original file!" << endl;
            return;
        }

        streampos fileSize = originalFile.tellg();
        originalFile.seekg(0, ios::beg);

        vector<unsigned char> originalFileData(fileSize);
        originalFile.read(reinterpret_cast<char*>(originalFileData.data()), fileSize);
        originalFile.close();

        cout << "Original file loaded. Size: " << fileSize << " bytes" << endl;

        // 验证文件大小是否匹配
        if ((size_t)fileSize != sigFile.fileSize) {
            cout << "Warning: File size mismatch!" << endl;
            cout << "  - Expected size: " << sigFile.fileSize << " bytes" << endl;
            cout << "  - Actual size: " << fileSize << " bytes" << endl;
        }

        // 计算文件哈希用于显示
        string fileHash = calculateFileHashString(originalFileData);
        cout << "  - File hash: " << fileHash << endl;

        // 验证签名
        cout << "\nVerifying signature..." << endl;
        bool isValid = verifySignature(publicKeyBlob, originalFileData, sigFile.signature);

        // 输出验证结果
        cout << "\n========================================" << endl;
        cout << "     Signature Verification Result     " << endl;
        cout << "========================================" << endl;

        if (isValid) {
            cout << "  ✅ SIGNATURE IS VALID!" << endl;
            cout << "\nThe file has not been tampered with and was signed with the corresponding private key." << endl;
        }
        else {
            cout << "  ❌ SIGNATURE IS INVALID!" << endl;
            cout << "\nThe file may have been tampered with or was signed with a different private key." << endl;
        }

        cout << "\nVerification details:" << endl;
        cout << "  - Signature file: " << signaturePath << endl;
        cout << "  - Original file: " << originalFilePath << endl;
        cout << "  - Original file name: " << sigFile.fileName << endl;
        cout << "  - Signed at: " << sigFile.timestamp << endl;
        cout << "  - File size: " << fileSize << " bytes" << endl;
        cout << "  - Signature size: " << sigFile.signature.size() << " bytes" << endl;
        cout << "  - File hash: " << fileHash << endl;
        cout << "========================================" << endl;
    }
}