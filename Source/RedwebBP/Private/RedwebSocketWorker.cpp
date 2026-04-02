#include "RedwebSocketWorker.h"
#include "RedwebSocketComponent.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "Misc/DateTime.h"
#include <string>

namespace
{
    static uint64 ReadBE64(const uint8* Data)
    {
        uint64 Result = 0;
        for (int32 i = 0; i < 8; ++i)
        {
            Result = (Result << 8) | Data[i];
        }
        return Result;
    }

}

FRedwebSocketWorker::FRedwebSocketWorker(URedwebSocketComponent* InOwner, const FString& InUrl)
    : Thread(NULL)
    , Owner(InOwner)
    , Url(InUrl)
    , bConnected(false)
#if PLATFORM_WINDOWS
    , SocketHandle(INVALID_SOCKET)
    , bWsaStarted(false)
#endif
{
}

FRedwebSocketWorker::~FRedwebSocketWorker()
{
    StopWorker();
}

bool FRedwebSocketWorker::Start()
{
    Thread = FRunnableThread::Create(this, TEXT("RedwebSocketWorker"));
    return Thread != NULL;
}

void FRedwebSocketWorker::StopWorker()
{
    Stop();
    CloseSocket();

    if (Thread)
    {
        Thread->WaitForCompletion();
        delete Thread;
        Thread = NULL;
    }
}

void FRedwebSocketWorker::Stop()
{
    StopTaskCounter.Increment();
}

bool FRedwebSocketWorker::IsConnected() const
{
    return bConnected;
}

bool FRedwebSocketWorker::EnqueueMessage(const FString& Message)
{
    if (!bConnected)
    {
        return false;
    }

    OutboundMessages.Enqueue(Message);
    return true;
}

uint32 FRedwebSocketWorker::Run()
{
#if !PLATFORM_WINDOWS
    EmitError(TEXT("UE4.7 compatibility build currently supports Windows only."), false);
    return 0;
#else
    if (!ConnectSocket())
    {
        return 0;
    }

    bConnected = true;
    EmitConnected();

    while (StopTaskCounter.GetValue() == 0)
    {
        FString OutMessage;
        while (OutboundMessages.Dequeue(OutMessage))
        {
            if (!SendTextFrame(OutMessage))
            {
                bConnected = false;
                CloseSocket();
                EmitError(TEXT("Failed sending WebSocket frame."), true);
                EmitDisconnected(true);
                return 0;
            }
        }

        bool bClosed = false;
        FString Incoming;
        if (!ReadFrame(Incoming, bClosed))
        {
            FPlatformProcess::Sleep(0.01f);
            continue;
        }

        if (bClosed)
        {
            bConnected = false;
            CloseSocket();
            EmitDisconnected(true);
            return 0;
        }

        EmitMessage(Incoming);
    }

    bConnected = false;
    CloseSocket();
    EmitDisconnected(false);
    return 0;
#endif
}

bool FRedwebSocketWorker::ConnectSocket()
{
#if !PLATFORM_WINDOWS
    return false;
#else
    FString Host, PathAndQuery, Error;
    int32 Port = 0;
    if (!ParseUrl(Url, Host, Port, PathAndQuery, Error))
    {
        EmitError(Error, false);
        return false;
    }

    WSADATA WsaData;
    if (WSAStartup(MAKEWORD(2, 2), &WsaData) != 0)
    {
        EmitError(TEXT("WSAStartup failed."), true);
        return false;
    }
    bWsaStarted = true;

    addrinfo Hints;
    FMemory::Memzero(Hints);
    Hints.ai_family = AF_UNSPEC;
    Hints.ai_socktype = SOCK_STREAM;
    Hints.ai_protocol = IPPROTO_TCP;

    FTCHARToUTF8 HostUtf8(*Host);
    FTCHARToUTF8 PortUtf8(*FString::FromInt(Port));
    addrinfo* Result = NULL;

    if (getaddrinfo(HostUtf8.Get(), PortUtf8.Get(), &Hints, &Result) != 0 || !Result)
    {
        EmitError(TEXT("getaddrinfo failed."), true);
        CloseSocket();
        return false;
    }

    for (addrinfo* Ptr = Result; Ptr != NULL; Ptr = Ptr->ai_next)
    {
        SocketHandle = socket(Ptr->ai_family, Ptr->ai_socktype, Ptr->ai_protocol);
        if (SocketHandle == INVALID_SOCKET)
        {
            continue;
        }

        if (connect(SocketHandle, Ptr->ai_addr, (int)Ptr->ai_addrlen) == SOCKET_ERROR)
        {
            closesocket(SocketHandle);
            SocketHandle = INVALID_SOCKET;
            continue;
        }

        break;
    }

    freeaddrinfo(Result);

    if (SocketHandle == INVALID_SOCKET)
    {
        EmitError(TEXT("Could not connect to host."), true);
        CloseSocket();
        return false;
    }

    u_long NonBlocking = 1;
    ioctlsocket(SocketHandle, FIONBIO, &NonBlocking);

    if (!PerformHandshake(Host, Port, PathAndQuery))
    {
        EmitError(TEXT("WebSocket handshake failed."), true);
        CloseSocket();
        return false;
    }

    return true;
#endif
}

void FRedwebSocketWorker::CloseSocket()
{
#if PLATFORM_WINDOWS
    if (SocketHandle != INVALID_SOCKET)
    {
        closesocket(SocketHandle);
        SocketHandle = INVALID_SOCKET;
    }

    if (bWsaStarted)
    {
        WSACleanup();
        bWsaStarted = false;
    }
#endif
}

bool FRedwebSocketWorker::PerformHandshake(const FString& Host, int32 Port, const FString& PathAndQuery)
{
#if !PLATFORM_WINDOWS
    return false;
#else
    TArray<uint8> KeyBytes;
    KeyBytes.AddUninitialized(16);
    for (int32 i = 0; i < 16; ++i)
    {
        KeyBytes[i] = (uint8)FMath::RandRange(0, 255);
    }

    const FString Key = SimpleBase64(KeyBytes);
    const FString HostHeader = Host + TEXT(":") + FString::FromInt(Port);

    FString Request =
        TEXT("GET ") + PathAndQuery + TEXT(" HTTP/1.1\r\n") +
        TEXT("Host: ") + HostHeader + TEXT("\r\n") +
        TEXT("Upgrade: websocket\r\n") +
        TEXT("Connection: Upgrade\r\n") +
        TEXT("Sec-WebSocket-Key: ") + Key + TEXT("\r\n") +
        TEXT("Sec-WebSocket-Version: 13\r\n") +
        TEXT("\r\n");

    FTCHARToUTF8 Utf8(*Request);
    if (!SendBytes((const uint8*)Utf8.Get(), Utf8.Length()))
    {
        return false;
    }

    std::string Response;
    uint8 Buffer[1024];
    const double EndTime = FPlatformTime::Seconds() + 5.0;
    while (FPlatformTime::Seconds() < EndTime)
    {
        int32 Bytes = recv(SocketHandle, (char*)Buffer, sizeof(Buffer), 0);
        if (Bytes > 0)
        {
            Response.append((const char*)Buffer, (size_t)Bytes);
            if (Response.find("\r\n\r\n") != std::string::npos)
            {
                break;
            }
        }
        else
        {
            const int32 Err = WSAGetLastError();
            if (Err != WSAEWOULDBLOCK)
            {
                break;
            }
            FPlatformProcess::Sleep(0.01f);
        }
    }

    return Response.find("HTTP/1.1 101") == 0 || Response.find("HTTP/1.0 101") == 0;
#endif
}

bool FRedwebSocketWorker::ReadFrame(FString& OutText, bool& bOutClosed)
{
    bOutClosed = false;
    OutText.Empty();

#if !PLATFORM_WINDOWS
    return false;
#else
    uint8 Header[2];
    int32 Peeked = recv(SocketHandle, (char*)Header, 2, MSG_PEEK);
    if (Peeked <= 0)
    {
        const int32 Err = WSAGetLastError();
        if (Err == WSAEWOULDBLOCK)
        {
            return false;
        }
        return false;
    }

    if (Peeked < 2)
    {
        return false;
    }

    if (!ReadExact(Header, 2))
    {
        return false;
    }

    const uint8 Opcode = Header[0] & 0x0F;
    const bool bMasked = (Header[1] & 0x80) != 0;
    uint64 PayloadLen = (Header[1] & 0x7F);

    if (PayloadLen == 126)
    {
        uint8 Extended[2];
        if (!ReadExact(Extended, 2))
        {
            return false;
        }
        PayloadLen = ((uint64)Extended[0] << 8) | Extended[1];
    }
    else if (PayloadLen == 127)
    {
        uint8 Extended[8];
        if (!ReadExact(Extended, 8))
        {
            return false;
        }
        PayloadLen = ReadBE64(Extended);
    }

    uint8 Mask[4] = {0,0,0,0};
    if (bMasked)
    {
        if (!ReadExact(Mask, 4))
        {
            return false;
        }
    }

    TArray<uint8> Payload;
    if (PayloadLen > 0)
    {
        if (PayloadLen > (uint64)INT_MAX)
        {
            return false;
        }

        Payload.AddUninitialized((int32)PayloadLen);
        if (!ReadExact(Payload.GetData(), (int32)PayloadLen))
        {
            return false;
        }
    }

    if (bMasked)
    {
        for (int32 i = 0; i < Payload.Num(); ++i)
        {
            Payload[i] ^= Mask[i % 4];
        }
    }

    if (Opcode == 0x8)
    {
        bOutClosed = true;
        return true;
    }

    if (Opcode == 0x9)
    {
        // Ping frame received. Ignore for now; caller loop will continue.
        return false;
    }

    if (Opcode == 0x1)
    {
        std::string Narrow((const char*)Payload.GetData(), (size_t)Payload.Num());
        OutText = UTF8_TO_TCHAR(Narrow.c_str());
        return true;
    }

    return false;
#endif
}

bool FRedwebSocketWorker::ReadExact(uint8* Buffer, int32 BytesToRead)
{
#if !PLATFORM_WINDOWS
    return false;
#else
    int32 ReadTotal = 0;
    const double EndTime = FPlatformTime::Seconds() + 5.0;

    while (ReadTotal < BytesToRead && FPlatformTime::Seconds() < EndTime)
    {
        int32 Result = recv(SocketHandle, (char*)Buffer + ReadTotal, BytesToRead - ReadTotal, 0);
        if (Result > 0)
        {
            ReadTotal += Result;
            continue;
        }

        if (Result == 0)
        {
            return false;
        }

        const int32 Err = WSAGetLastError();
        if (Err == WSAEWOULDBLOCK)
        {
            FPlatformProcess::Sleep(0.005f);
            continue;
        }

        return false;
    }

    return ReadTotal == BytesToRead;
#endif
}

bool FRedwebSocketWorker::SendBytes(const uint8* Data, int32 BytesToSend)
{
#if !PLATFORM_WINDOWS
    return false;
#else
    int32 SentTotal = 0;
    while (SentTotal < BytesToSend)
    {
        int32 Sent = send(SocketHandle, (const char*)Data + SentTotal, BytesToSend - SentTotal, 0);
        if (Sent == SOCKET_ERROR)
        {
            const int32 Err = WSAGetLastError();
            if (Err == WSAEWOULDBLOCK)
            {
                FPlatformProcess::Sleep(0.005f);
                continue;
            }
            return false;
        }

        SentTotal += Sent;
    }

    return true;
#endif
}

bool FRedwebSocketWorker::SendTextFrame(const FString& Text)
{
#if !PLATFORM_WINDOWS
    return false;
#else
    FTCHARToUTF8 Utf8(*Text);
    const uint8* Payload = (const uint8*)Utf8.Get();
    const int32 PayloadLen = Utf8.Length();

    TArray<uint8> Frame;
    Frame.Add(0x81);

    if (PayloadLen < 126)
    {
        Frame.Add((uint8)(0x80 | PayloadLen));
    }
    else if (PayloadLen <= 65535)
    {
        Frame.Add(0x80 | 126);
        Frame.Add((uint8)((PayloadLen >> 8) & 0xFF));
        Frame.Add((uint8)(PayloadLen & 0xFF));
    }
    else
    {
        Frame.Add(0x80 | 127);
        uint64 Len64 = (uint64)PayloadLen;
        for (int32 Shift = 56; Shift >= 0; Shift -= 8)
        {
            Frame.Add((uint8)((Len64 >> Shift) & 0xFF));
        }
    }

    uint8 Mask[4];
    for (int32 i = 0; i < 4; ++i)
    {
        Mask[i] = (uint8)FMath::RandRange(0, 255);
        Frame.Add(Mask[i]);
    }

    for (int32 i = 0; i < PayloadLen; ++i)
    {
        Frame.Add(Payload[i] ^ Mask[i % 4]);
    }

    return SendBytes(Frame.GetData(), Frame.Num());
#endif
}

bool FRedwebSocketWorker::ParseUrl(const FString& InUrl, FString& OutHost, int32& OutPort, FString& OutPathAndQuery, FString& OutError) const
{
    OutError.Empty();
    OutHost.Empty();
    OutPort = 0;
    OutPathAndQuery = TEXT("/");

    FString Working = InUrl;
    Working.TrimStartAndEndInline();
    if (!Working.StartsWith(TEXT("ws://")))
    {
        OutError = TEXT("UE4.7 compatibility build only supports ws:// URLs.");
        return false;
    }

    Working = Working.RightChop(5);
    FString HostPort;
    int32 SlashIdx = INDEX_NONE;
    if (Working.FindChar('/', SlashIdx))
    {
        HostPort = Working.Left(SlashIdx);
        OutPathAndQuery = Working.Mid(SlashIdx);
    }
    else
    {
        HostPort = Working;
    }

    int32 ColonIdx = INDEX_NONE;
    if (HostPort.FindLastChar(':', ColonIdx))
    {
        OutHost = HostPort.Left(ColonIdx);
        OutPort = FCString::Atoi(*HostPort.Mid(ColonIdx + 1));
    }
    else
    {
        OutHost = HostPort;
        OutPort = 80;
    }

    if (OutHost.IsEmpty())
    {
        OutError = TEXT("URL is missing host.");
        return false;
    }

    if (OutPort <= 0)
    {
        OutError = TEXT("URL port is invalid.");
        return false;
    }

    return true;
}

FString FRedwebSocketWorker::SimpleBase64(const TArray<uint8>& Bytes) const
{
    static const TCHAR* Alphabet = TEXT("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");
    FString Out;
    int32 i = 0;

    while (i < Bytes.Num())
    {
        const int32 b0 = Bytes[i++];
        const int32 b1 = i < Bytes.Num() ? Bytes[i++] : -1;
        const int32 b2 = i < Bytes.Num() ? Bytes[i++] : -1;

        Out.AppendChar(Alphabet[(b0 >> 2) & 0x3F]);
        Out.AppendChar(Alphabet[((b0 & 0x3) << 4) | ((b1 >= 0 ? b1 : 0) >> 4)]);
        Out.AppendChar(b1 >= 0 ? Alphabet[((b1 & 0xF) << 2) | ((b2 >= 0 ? b2 : 0) >> 6)] : '=');
        Out.AppendChar(b2 >= 0 ? Alphabet[b2 & 0x3F] : '=');
    }

    return Out;
}

void FRedwebSocketWorker::EmitConnected()
{
    if (!Owner) return;
    FSimpleDelegateGraphTask::CreateAndDispatchWhenReady(FSimpleDelegateGraphTask::FDelegate::CreateLambda([this]()
    {
        if (Owner)
        {
            Owner->HandleWorkerConnected();
        }
    }), TStatId(), nullptr, ENamedThreads::GameThread);
}

void FRedwebSocketWorker::EmitDisconnected(bool bShouldAttemptReconnect)
{
    if (!Owner) return;
    FSimpleDelegateGraphTask::CreateAndDispatchWhenReady(FSimpleDelegateGraphTask::FDelegate::CreateLambda([this, bShouldAttemptReconnect]()
    {
        if (Owner)
        {
            Owner->HandleWorkerDisconnected(bShouldAttemptReconnect);
        }
    }), TStatId(), nullptr, ENamedThreads::GameThread);
}

void FRedwebSocketWorker::EmitError(const FString& Error, bool bShouldAttemptReconnect)
{
    if (!Owner) return;
    FSimpleDelegateGraphTask::CreateAndDispatchWhenReady(FSimpleDelegateGraphTask::FDelegate::CreateLambda([this, Error, bShouldAttemptReconnect]()
    {
        if (Owner)
        {
            Owner->HandleWorkerError(Error, bShouldAttemptReconnect);
        }
    }), TStatId(), nullptr, ENamedThreads::GameThread);
}

void FRedwebSocketWorker::EmitMessage(const FString& Message)
{
    if (!Owner) return;
    FSimpleDelegateGraphTask::CreateAndDispatchWhenReady(FSimpleDelegateGraphTask::FDelegate::CreateLambda([this, Message]()
    {
        if (Owner)
        {
            Owner->HandleWorkerMessage(Message);
        }
    }), TStatId(), nullptr, ENamedThreads::GameThread);
}
