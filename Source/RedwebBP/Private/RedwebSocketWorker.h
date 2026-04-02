#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Containers/Queue.h"
#include "HAL/ThreadSafeCounter.h"

#if PLATFORM_WINDOWS
    #include "Windows/AllowWindowsPlatformTypes.h"
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #include "Windows/HideWindowsPlatformTypes.h"
#endif

class URedwebSocketComponent;

class FRedwebSocketWorker : public FRunnable
{
public:
    FRedwebSocketWorker(URedwebSocketComponent* InOwner, const FString& InUrl);
    virtual ~FRedwebSocketWorker();

    bool Start();
    void StopWorker();
    bool EnqueueMessage(const FString& Message);
    bool IsConnected() const;

    virtual uint32 Run() override;
    virtual void Stop() override;

private:
    bool ConnectSocket();
    void CloseSocket();
    bool PerformHandshake(const FString& Host, int32 Port, const FString& PathAndQuery);
    bool SendTextFrame(const FString& Text);
    bool ReadFrame(FString& OutText, bool& bOutClosed);
    bool ReadExact(uint8* Buffer, int32 BytesToRead);
    bool SendBytes(const uint8* Data, int32 BytesToSend);
    bool ParseUrl(const FString& InUrl, FString& OutHost, int32& OutPort, FString& OutPathAndQuery, FString& OutError) const;
    FString SimpleBase64(const TArray<uint8>& Bytes) const;
    void EmitConnected();
    void EmitDisconnected(bool bShouldAttemptReconnect);
    void EmitError(const FString& Error, bool bShouldAttemptReconnect);
    void EmitMessage(const FString& Message);

private:
    FRunnableThread* Thread;
    FThreadSafeCounter StopTaskCounter;
    TQueue<FString> OutboundMessages;
    URedwebSocketComponent* Owner;
    FString Url;
    bool bConnected;

#if PLATFORM_WINDOWS
    SOCKET SocketHandle;
    bool bWsaStarted;
#endif
};
