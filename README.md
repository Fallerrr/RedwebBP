# Redweb Blueprint Sockets

`RedwebBP` is a Blueprint-friendly WebSocket client plugin for Unreal Engine projects that need to connect to Redweb-style route endpoints from Blueprint.

This plugin exposes a single actor component, `RedwebSocketComponent`, which can:
- connect to a `ws://` endpoint
- append a route path and query parameters
- send raw or JSON messages from Blueprint
- emit connection, error, and message events back to Blueprint
- optionally reconnect and send heartbeat messages

## Current support

- Unreal Engine `4.27`
- Windows
- `ws://` only
- text WebSocket frames only

## Current status

This plugin was updated and built successfully in a real UE `4.27` environment with Visual Studio 2019 Build Tools.

It now mounts in the project without the old `Incompatible or missing module: RedwebBP` startup failure.

## Installation

Place the plugin folder at:

```text
YourProject/Plugins/RedwebBP
```

The important files/folders are:

- `RedwebBP.uplugin`
- `Source/`
- `Resources/`
- `Binaries/Win64/` if you want to use the prebuilt editor DLL

If Unreal asks to rebuild the plugin, allow it.

## Blueprint quick start

1. Enable the plugin in the project if it is not already enabled.
2. Add a `RedwebSocketComponent` to an Actor or Blueprint.
3. Configure:
   - `ServerUrl`, for example `ws://127.0.0.1:3000`
   - `RoutePath`, for example `/chat`
   - optional `QueryParams`
4. Bind to:
   - `OnConnected`
   - `OnDisconnected`
   - `OnError`
   - `OnRawMessage`
   - `OnTypedMessage`
5. Either:
   - leave `bAutoConnect` enabled to connect on `BeginPlay`
   - or call `Connect()` manually
6. Send messages with `SendRaw`, `SendJson`, or `SendTypedFields`

## Main Blueprint API

### Properties

`ServerUrl`
- Base server URL.
- Expected format: `ws://host:port`
- Example: `ws://127.0.0.1:3000`

`RoutePath`
- Path appended to the base URL.
- Example: `/chat`

`QueryParams`
- Array of key/value pairs appended as URL query parameters.
- Keys and values are URL-encoded before sending.

`bAutoConnect`
- If true, the component attempts to connect during `BeginPlay`.

`bAutoReconnect`
- If true, the component schedules a reconnect after connection errors or remote disconnects.

`ReconnectDelaySeconds`
- Delay before the reconnect attempt.

`HeartbeatIntervalSeconds`
- Interval for sending the heartbeat message after connection.
- If `<= 0`, heartbeat is disabled.

`HeartbeatMessage`
- Raw text sent on each heartbeat tick.
- Default value:

```json
{"type":"ping"}
```

## Available Blueprint nodes

These are the main Blueprint-facing nodes exposed by `RedwebSocketComponent`.

### Node cheat sheet

| Node | Type | Inputs | Outputs | What it does |
| --- | --- | --- | --- | --- |
| `Connect` | Function | none | none | Starts the worker and attempts a WebSocket connection. |
| `Disconnect` | Function | none | none | Stops the worker and prevents auto-reconnect for that disconnect. |
| `IsConnected` | Pure function | none | `bool` | Returns the current connection state. |
| `SendRaw` | Function | `Message: FString` | `bool` | Sends the exact string as a text WebSocket frame. |
| `SendJson` | Function | `JsonPayload: FString`, `Type: FString` | `bool` | Sends JSON directly, or injects a top-level `type` field first. |
| `SendTypedFields` | Function | `Type: FString`, `Fields: TArray<FRedwebKeyValue>` | `bool` | Builds a JSON object from key/value fields and sends it. |
| `SendHeartbeat` | Function | none | none | Sends the configured heartbeat message if one is set. |
| `OnConnected` | Event | none | execution event | Fires after connection and handshake succeed. |
| `OnDisconnected` | Event | none | execution event | Fires when the connection closes. |
| `OnError` | Event | `Error: FString` | execution event | Fires when a connection or transport error occurs. |
| `OnRawMessage` | Event | `Message: FString` | execution event | Fires for every incoming text message. |
| `OnTypedMessage` | Event | `Type: FString`, `PayloadJson: FString` | execution event | Fires for incoming JSON messages that contain a top-level `type`. |

### Connection nodes

`Connect`
- Starts the socket worker and attempts to connect to the built URL.
- Clears any pending reconnect timer before trying again.

`Disconnect`
- Stops the socket worker.
- Marks the disconnect as intentional, so auto-reconnect does not trigger.

`IsConnected`
- Returns whether the component currently considers the socket connected.

### Send nodes

`SendRaw`
- Sends the exact string you provide as a text WebSocket frame.
- Best for already-formatted JSON or plain text payloads.
- Returns `false` if there is no active connection.

`SendJson`
- Sends a JSON payload string.
- If `Type` is empty, the payload is sent unchanged.
- If `Type` is set, the plugin parses the payload as JSON, adds a top-level `type` field, and sends the merged result.
- If the payload is not valid JSON, it is wrapped into a simple object with:
  - `data`
  - `type`

`SendTypedFields`
- Builds a JSON object from:
  - a `Type`
  - an array of `FRedwebKeyValue` entries
- Sends the generated JSON as a text WebSocket frame.
- Useful when building small payloads directly in Blueprint without hand-writing JSON strings.

`SendHeartbeat`
- Internal heartbeat send function exposed as a `UFUNCTION`.
- Normally driven by the timer system, not called manually.
- Sends the current `HeartbeatMessage` if it is not empty.

### Event nodes

`OnConnected`
- Fires after the socket connects successfully and the WebSocket handshake completes.
- Good place to send an initial join/auth message.

`OnDisconnected`
- Fires when the connection closes.
- Fired for both remote disconnects and intentional local disconnects.

`OnError`
- Fires when the plugin encounters a connection or transport error.
- Provides an error string.

`OnRawMessage`
- Fires for every incoming text message exactly as received.
- Useful when you want full manual parsing in Blueprint.

`OnTypedMessage`
- Fires when the incoming message is valid JSON and includes a top-level `type` field.
- Outputs:
  - `Type`
  - `PayloadJson`
- `PayloadJson` is the same JSON message with the `type` field removed.

### Functions

`Connect()`
- Starts the socket worker and attempts a connection.

`Disconnect()`
- Stops the worker and prevents reconnect for that intentional disconnect.

`SendRaw(Message)`
- Sends the exact string as a text WebSocket frame.
- Returns `false` if not connected.

`SendJson(JsonPayload, Type)`
- If `Type` is empty, sends `JsonPayload` as-is.
- If `Type` is provided, the plugin parses `JsonPayload` as JSON, adds a top-level `type` field, and sends the result.
- If `JsonPayload` is not valid JSON, it is wrapped like this:

```json
{"data":"original payload","type":"YourType"}
```

`SendTypedFields(Type, Fields)`
- Creates a JSON object from a `type` plus an array of key/value pairs, then sends it.

`IsConnected()`
- Returns the worker's current connection state.

### Events

`OnConnected`
- Fired after the socket connects and the WebSocket handshake succeeds.

`OnDisconnected`
- Fired when the connection closes.

`OnError(Error)`
- Fired when the worker reports a connection or transport error.

`OnRawMessage(Message)`
- Fired for every received text frame.

`OnTypedMessage(Type, PayloadJson)`
- Fired only when the incoming message is valid JSON and contains a top-level `type` field.
- `PayloadJson` is the original JSON with the `type` field removed.

Example incoming message:

```json
{"type":"chat","user":"alice","text":"hello"}
```

Results:
- `OnRawMessage` receives the full JSON string
- `OnTypedMessage` receives:
  - `Type = "chat"`
  - `PayloadJson = {"user":"alice","text":"hello"}`

## Connection behavior

The full request URL is built like this:

```text
ServerUrl + RoutePath + ?QueryParams
```

Example:

```text
ws://127.0.0.1:3000/chat?room=lobby&user=alice
```

Behavior details:
- trailing `/` characters are removed from `ServerUrl`
- `RoutePath` is forced to start with `/`
- query parameters are only added when the key is non-empty

## Reconnect behavior

Reconnect only happens when:
- `bAutoReconnect` is true
- the disconnect/error was not caused by calling `Disconnect()`

The component does not reconnect after an intentional shutdown.

## Heartbeat behavior

Heartbeat starts only after a successful connection and stops on disconnect.

The plugin does not implement protocol-level ping/pong handling beyond receiving frames. The expected keepalive pattern is sending your own app-level heartbeat message, usually JSON.

## Limitations

- Windows only
- `ws://` only, not `wss://`
- text frames only
- no binary payload support
- incoming typed events require valid JSON with a top-level `type`
- designed around Blueprint usage, not a full general-purpose WebSocket stack

## Example Blueprint message flow

### Send a typed JSON payload

Call:

```text
SendTypedFields(
  Type = "join",
  Fields = [
    { Key = "room", Value = "lobby" },
    { Key = "user", Value = "alice" }
  ]
)
```

Outgoing JSON:

```json
{"type":"join","room":"lobby","user":"alice"}
```

### Send raw JSON directly

Call:

```text
SendRaw("{\"type\":\"chat\",\"text\":\"hello\"}")
```

## Troubleshooting

### Plugin does not load

Check:
- the plugin lives under `YourProject/Plugins/RedwebBP`
- the project is running in UE `4.27`
- `Binaries/Win64/UE4Editor-RedwebBP.dll` exists if you expect to use prebuilt binaries
- Visual Studio 2019 Build Tools are installed if Unreal needs to rebuild from source

### Connection fails immediately

Check:
- `ServerUrl` starts with `ws://`
- the host and port are reachable
- the route path is correct
- your Redweb server accepts plain WebSocket upgrade requests on that route

### `OnTypedMessage` never fires

That event only fires when the incoming message:
- is valid JSON
- contains a top-level `type` field

If not, you will still receive `OnRawMessage`.

### `SendRaw` returns false

This usually means the plugin is not connected yet, or the worker already disconnected.

## File overview

- [RedwebBP.uplugin](./RedwebBP.uplugin)
- [README.md](./README.md)
- [RedwebSocketComponent.h](./Source/RedwebBP/Public/RedwebSocketComponent.h)
- [RedwebSocketComponent.cpp](./Source/RedwebBP/Private/RedwebSocketComponent.cpp)
- [RedwebSocketWorker.h](./Source/RedwebBP/Private/RedwebSocketWorker.h)
- [RedwebSocketWorker.cpp](./Source/RedwebBP/Private/RedwebSocketWorker.cpp)
