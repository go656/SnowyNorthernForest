// SnowyNorthernForest
// Loads the heightmap image, builds terrain, and lets the camera look around.
// Controls: WASD move, Q/E down/up, arrow keys look, Shift fast.

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <DirectXMath.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace DirectX;

namespace {

constexpr wchar_t kWindowClassName[] = L"SnowyNorthernForestWindow";
constexpr wchar_t kWindowTitle[] = L"Snowy Northern Forest";

// Heightmap settings (assets/heightmap/snowy-forest-heightmap.json).
constexpr float kWorldWidth = 120.0f;   // metres, west-east
constexpr float kWorldDepth = 90.0f;    // metres, south-north
constexpr float kMinHeight = -5.0f;
constexpr float kMaxHeight = 35.0f;
constexpr int kGridStep = 2;            // use every 2nd pixel: 256 x 192 vertices

ComPtr<ID3D11Device> g_device;
ComPtr<ID3D11DeviceContext> g_context;
ComPtr<IDXGISwapChain> g_swapChain;
ComPtr<ID3D11RenderTargetView> g_renderTargetView;
ComPtr<ID3D11DepthStencilView> g_depthStencilView;
ComPtr<ID3D11Buffer> g_vertexBuffer;
ComPtr<ID3D11Buffer> g_indexBuffer;
ComPtr<ID3D11Buffer> g_riverVertexBuffer;
ComPtr<ID3D11Buffer> g_riverIndexBuffer;
ComPtr<ID3D11PixelShader> g_waterPixelShader;
ComPtr<ID3D11VertexShader> g_waterVertexShader;
ComPtr<ID3D11BlendState> g_waterBlendState;
ComPtr<ID3D11DepthStencilState> g_waterDepthState;
UINT g_riverIndexCount = 0;
ComPtr<ID3D11Buffer> g_waterfallVertexBuffer;
ComPtr<ID3D11Buffer> g_waterfallIndexBuffer;
ComPtr<ID3D11PixelShader> g_waterfallPixelShader;
UINT g_waterfallIndexCount = 0;
XMFLOAT3 g_riverStart{0.0f, 0.0f, 0.0f};
std::vector<XMFLOAT2> g_riverCentre;
ComPtr<ID3D11Buffer> g_treeVertexBuffer;
ComPtr<ID3D11Buffer> g_treeIndexBuffer;
UINT g_treeIndexCount = 0;
ComPtr<ID3D11Buffer> g_rockVertexBuffer;
ComPtr<ID3D11Buffer> g_rockIndexBuffer;
UINT g_rockIndexCount = 0;
ComPtr<ID3D11Buffer> g_playerVertexBuffer;
ComPtr<ID3D11Buffer> g_playerIndexBuffer;
UINT g_playerIndexCount = 0;
XMFLOAT3 g_playerPosition{-32.0f, 0.0f, -34.0f};
float g_playerYaw = 0.35f;
ComPtr<ID3D11Buffer> g_structureVertexBuffer;
ComPtr<ID3D11Buffer> g_structureIndexBuffer;
UINT g_structureIndexCount = 0;
XMFLOAT3 g_bridgeCentre{0.0f, 0.0f, 0.0f};
XMFLOAT3 g_deckPosition{0.0f, 0.0f, 0.0f};
ComPtr<ID3D11Buffer> g_wheelVertexBuffer;
ComPtr<ID3D11Buffer> g_wheelIndexBuffer;
UINT g_wheelIndexCount = 0;
XMFLOAT3 g_wheelPosition{0.0f, 0.0f, 0.0f};
float g_wheelAngle = 0.0f;
float g_flow = 0.25f;  // 0..1, rises as sluice gates open
ComPtr<ID3D11Buffer> g_bridgeVertexBuffer;
ComPtr<ID3D11Buffer> g_bridgeIndexBuffer;
UINT g_bridgeIndexCount = 0;
float g_bridgeAngle = 0.42f;  // raised; lowers to 0 when all gates are open
ComPtr<ID3D11Buffer> g_gateFrameVertexBuffer;
ComPtr<ID3D11Buffer> g_streamVertexBuffer;
ComPtr<ID3D11Buffer> g_streamIndexBuffer;
UINT g_streamIndexCount = 0;
ComPtr<ID3D11Buffer> g_gateFrameIndexBuffer;
UINT g_gateFrameIndexCount = 0;
ComPtr<ID3D11Buffer> g_gateBoardVertexBuffer;
ComPtr<ID3D11Buffer> g_gateBoardIndexBuffer;
UINT g_gateBoardIndexCount = 0;
struct SluiceGate {
    XMFLOAT3 position;
    float yaw = 0.0f;  // local +Z (the channel) points toward the river
    float openAmount = 0.0f;  // 0 closed, 1 open
    bool opened = false;
};
SluiceGate g_gates[3];
bool g_cleared = false;
ComPtr<ID3D11Buffer> g_hudVertexBuffer;
ComPtr<ID3D11VertexShader> g_hudVertexShader;
ComPtr<ID3D11PixelShader> g_hudPixelShader;
std::vector<float> g_heights;
int g_heightmapWidth = 0;
int g_heightmapHeight = 0;
float g_elapsedTime = 0.0f;
std::string g_shaderError;
ComPtr<ID3D11Buffer> g_constantBuffer;
ComPtr<ID3D11VertexShader> g_vertexShader;
ComPtr<ID3D11PixelShader> g_pixelShader;
ComPtr<ID3D11InputLayout> g_inputLayout;
UINT g_indexCount = 0;
int g_windowWidth = 1280;
int g_windowHeight = 720;

// Camera: start in the south-west, looking north toward the waterfall.
XMFLOAT3 g_cameraPosition{-35.0f, 18.0f, -55.0f};
float g_yaw = 0.35f;    // radians, 0 = looking toward +Z (north)
float g_pitch = -0.18f;

struct Vertex {
    XMFLOAT3 position;
    XMFLOAT3 normal;
    XMFLOAT3 color;
};

struct ConstantBuffer {
    XMMATRIX world;
    XMMATRIX worldViewProjection;
    XMFLOAT4 lightDirection;  // xyz: direction toward the sun
    XMFLOAT4 params;          // x: elapsed time, y: flow amount (0..1), z: fresnel on/off
    XMFLOAT4 cameraPosition;  // xyz: camera position
};

const char* kShaderSource = R"(
cbuffer Constants : register(b0) {
    row_major float4x4 world;
    row_major float4x4 worldViewProjection;
    float4 lightDirection;
    float4 params;
    float4 cameraPosition;
};

struct VSInput {
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float3 color    : COLOR;
};

struct VSOutput {
    float4 position : SV_POSITION;
    float3 normal   : NORMAL;
    float3 color    : COLOR;
    float3 worldPosition : TEXCOORD0;
};

VSOutput VSMain(VSInput input) {
    VSOutput output;
    float4 worldPos = mul(float4(input.position, 1.0f), world);
    output.position = mul(worldPos, worldViewProjection);
    output.normal = input.normal;
    output.color = input.color;
    output.worldPosition = worldPos.xyz;
    return output;
}

VSOutput WaterVSMain(VSInput input) {
    VSOutput output;
    float3 position = input.position;
    // Waves: the middle of the river moves, the banks stay pinned.
    float edge = 1.0f - abs(input.color.x);
    float amplitude = (0.10f + 0.25f * params.y) * edge;
    position.y += sin(position.z * 1.1f - params.x * (2.0f + 5.0f * params.y)) * amplitude;
    position.y += sin(position.x * 3.1f + position.z * 0.7f - params.x * 3.0f) * amplitude * 0.5f;
    output.position = mul(float4(position, 1.0f), worldViewProjection);
    output.normal = input.normal;
    output.color = input.color;
    output.worldPosition = position;
    return output;
}

float4 PSMain(VSOutput input) : SV_TARGET {
    float3 normal = normalize(input.normal);
    float diffuse = saturate(dot(normal, normalize(lightDirection.xyz)));
    float ambient = 0.35f;
    float3 lit = input.color * (ambient + 0.75f * diffuse);
    // Snow shadows lean blue, sunlit snow stays warm white.
    lit = lerp(lit * float3(0.75f, 0.85f, 1.1f), lit * float3(1.05f, 1.0f, 0.95f), diffuse);
    return float4(lit, 1.0f);
}

float4 WaterPSMain(VSOutput input) : SV_TARGET {
    // input.color.x: across the river (-1..1), input.color.y: along the river.
    float time = params.x;
    float flow = params.y;
    float across = abs(input.color.x);
    float3 deep = float3(0.08f, 0.28f, 0.42f);
    float3 shallow = float3(0.45f, 0.68f, 0.80f);
    float3 ice = float3(0.85f, 0.92f, 0.98f);
    float3 color = lerp(shallow, deep, smoothstep(1.0f, 0.25f, across));
    // Frozen edges: ice near the banks, open water in the middle.
    float iceMix = smoothstep(0.55f, 0.95f, across) * (1.0f - 0.6f * flow);
    color = lerp(color, ice, iceMix);
    float alpha = lerp(0.82f, 0.96f, iceMix);
    {
        // Fresnel reflection: grazing angles mirror the sky,
        // looking straight down shows the riverbed.
        float3 normal = normalize(float3(
            sin(input.color.y * 2.2f + time * (1.5f + 4.0f * flow)) * 0.08f,
            1.0f,
            cos(input.color.x * 5.0f + time) * 0.08f));
        float3 viewDirection = normalize(cameraPosition.xyz - input.worldPosition);
        float cosTheta = saturate(dot(normal, viewDirection));
        float fresnel = 0.02f + 0.98f * pow(1.0f - cosTheta, 5.0f);
        float3 skyColor = float3(0.62f, 0.76f, 0.90f);
        color = lerp(color, skyColor, fresnel * (1.0f - iceMix));
        alpha = lerp(alpha, 1.0f, fresnel * 0.7f);
    }
    return float4(color, alpha);
}

float4 WaterfallPSMain(VSOutput input) : SV_TARGET {
    // input.color.x: across (-1..1), input.color.y: 0 at top, 1 at bottom.
    float time = params.x;
    float flow = params.y;
    float across = abs(input.color.x);
    float fall = input.color.y;
    float streaks = sin(input.color.x * 18.0f + sin(fall * 6.0f - time * 2.0f) * 1.5f);
    float foam = smoothstep(0.2f, 1.0f, streaks) * 0.18f;
    float3 deep = float3(0.25f, 0.50f, 0.68f);
    float3 white = float3(0.92f, 0.97f, 1.0f);
    float3 color = lerp(deep, white, 0.62f + foam + fall * 0.25f);
    // Icicles cling to both edges; they shrink as the flow grows.
    float iceMix = smoothstep(0.55f, 0.95f, across) * (1.0f - 0.7f * flow);
    color = lerp(color, float3(0.85f, 0.92f, 0.98f), iceMix);
    float alpha = (0.85f + 0.15f * flow) * smoothstep(1.0f, 0.8f, across);
    alpha *= smoothstep(0.0f, 0.08f, fall) * 0.3f + 0.7f;
    return float4(color, saturate(alpha));
}

struct HudVSOutput {
    float4 position : SV_POSITION;
    float4 color : COLOR;
};

HudVSOutput HudVSMain(float3 position : POSITION, float3 normal : NORMAL,
                      float3 color : COLOR) {
    HudVSOutput output;
    output.position = float4(position.xy, 0.0f, 1.0f);
    output.color = float4(color, position.z);
    return output;
}

float4 HudPSMain(HudVSOutput input) : SV_TARGET {
    return input.color;
}
)";

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    if (message == WM_SIZE && g_swapChain) {
        g_windowWidth = LOWORD(lParam);
        g_windowHeight = HIWORD(lParam);
        g_renderTargetView.Reset();
        g_depthStencilView.Reset();
        if (SUCCEEDED(g_swapChain->ResizeBuffers(0, g_windowWidth, g_windowHeight,
                                                 DXGI_FORMAT_UNKNOWN, 0))) {
            ComPtr<ID3D11Texture2D> backBuffer;
            if (SUCCEEDED(g_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) {
                g_device->CreateRenderTargetView(backBuffer.Get(), nullptr, &g_renderTargetView);
            }
            D3D11_TEXTURE2D_DESC depthDesc{};
            depthDesc.Width = static_cast<UINT>(g_windowWidth);
            depthDesc.Height = static_cast<UINT>(g_windowHeight);
            depthDesc.MipLevels = 1;
            depthDesc.ArraySize = 1;
            depthDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
            depthDesc.SampleDesc.Count = 1;
            depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
            ComPtr<ID3D11Texture2D> depthTexture;
            if (SUCCEEDED(g_device->CreateTexture2D(&depthDesc, nullptr, &depthTexture))) {
                g_device->CreateDepthStencilView(depthTexture.Get(), nullptr, &g_depthStencilView);
            }
        }
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool CreateViews() {
    ComPtr<ID3D11Texture2D> backBuffer;
    if (FAILED(g_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) {
        return false;
    }
    if (FAILED(g_device->CreateRenderTargetView(backBuffer.Get(), nullptr, &g_renderTargetView))) {
        return false;
    }
    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width = static_cast<UINT>(g_windowWidth);
    depthDesc.Height = static_cast<UINT>(g_windowHeight);
    depthDesc.MipLevels = 1;
    depthDesc.ArraySize = 1;
    depthDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> depthTexture;
    if (FAILED(g_device->CreateTexture2D(&depthDesc, nullptr, &depthTexture))) {
        return false;
    }
    return SUCCEEDED(g_device->CreateDepthStencilView(depthTexture.Get(), nullptr, &g_depthStencilView));
}

bool InitializeDirectX(HWND hwnd) {
    RECT rect{};
    GetClientRect(hwnd, &rect);
    g_windowWidth = rect.right - rect.left;
    g_windowHeight = rect.bottom - rect.top;

    DXGI_SWAP_CHAIN_DESC swapChainDesc{};
    swapChainDesc.BufferCount = 1;
    swapChainDesc.BufferDesc.Width = static_cast<UINT>(g_windowWidth);
    swapChainDesc.BufferDesc.Height = static_cast<UINT>(g_windowHeight);
    swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.OutputWindow = hwnd;
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.Windowed = TRUE;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL featureLevels[] = {D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, featureLevels, 1,
        D3D11_SDK_VERSION, &swapChainDesc, &g_swapChain, &g_device, nullptr, &g_context);
    if (FAILED(hr)) {
        return false;
    }
    return CreateViews();
}

// Loads a 16-bit grayscale PNG with WIC. Returns heights in metres.
bool LoadHeightmap(const wchar_t* path, std::vector<float>& heights, int& width, int& height) {
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                                            WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr)) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        return false;
    }
    UINT w = 0;
    UINT h = 0;
    frame->GetSize(&w, &h);
    width = static_cast<int>(w);
    height = static_cast<int>(h);

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter))) {
        return false;
    }
    hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat16bppGray,
                               WICBitmapDitherTypeNone, nullptr, 0.0,
                               WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        return false;
    }
    std::vector<uint16_t> pixels(static_cast<size_t>(w) * h);
    hr = converter->CopyPixels(nullptr, w * sizeof(uint16_t),
                               static_cast<UINT>(pixels.size() * sizeof(uint16_t)),
                               reinterpret_cast<BYTE*>(pixels.data()));
    if (FAILED(hr)) {
        return false;
    }
    heights.resize(pixels.size());
    for (size_t i = 0; i < pixels.size(); ++i) {
        float t = pixels[i] / 65535.0f;
        heights[i] = kMinHeight + t * (kMaxHeight - kMinHeight);
    }
    return true;
}

float SampleHeight(const std::vector<float>& heights, int width, int height, int x, int y) {
    x = std::clamp(x, 0, width - 1);
    y = std::clamp(y, 0, height - 1);
    return heights[static_cast<size_t>(y) * width + x];
}

bool BuildTerrain() {
    std::vector<float> heights;
    int width = 0;
    int height = 0;
    const wchar_t* candidates[] = {
        L"assets/heightmap/snowy-forest-heightmap.png",
        L"../assets/heightmap/snowy-forest-heightmap.png",
        L"../../assets/heightmap/snowy-forest-heightmap.png",
    };
    bool loaded = false;
    for (const wchar_t* path : candidates) {
        if (LoadHeightmap(path, heights, width, height)) {
            loaded = true;
            break;
        }
    }
    if (!loaded) {
        return false;
    }
    g_heights = heights;
    g_heightmapWidth = width;
    g_heightmapHeight = height;

    const int cols = (width - 1) / kGridStep + 1;
    const int rows = (height - 1) / kGridStep + 1;
    std::vector<Vertex> vertices;
    vertices.reserve(static_cast<size_t>(cols) * rows);

    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            int px = col * kGridStep;
            int py = row * kGridStep;
            float h = SampleHeight(heights, width, height, px, py);
            // Image top is north (+Z), image left is west (-X).
            // DirectX left-handed: +X east, +Y up, +Z north (into the screen).
            float x = -kWorldWidth * 0.5f + kWorldWidth * px / (width - 1);
            float z = kWorldDepth * 0.5f - kWorldDepth * py / (height - 1);

            float dx = kWorldWidth * kGridStep / (width - 1);
            float dz = kWorldDepth * kGridStep / (height - 1);
            float hL = SampleHeight(heights, width, height, px - kGridStep, py);
            float hR = SampleHeight(heights, width, height, px + kGridStep, py);
            float hU = SampleHeight(heights, width, height, px, py - kGridStep);
            float hD = SampleHeight(heights, width, height, px, py + kGridStep);
            XMVECTOR normal = XMVector3Normalize(
                XMVectorSet(-(hR - hL) / (2.0f * dx), 1.0f, (hD - hU) / (2.0f * dz), 0.0f));

            Vertex vertex{};
            vertex.position = {x, h, z};
            XMStoreFloat3(&vertex.normal, normal);

            // Snow on gentle ground, dark rock on steep slopes, deep blue-green
            // in the low valley.
            float slope = 1.0f - XMVectorGetY(normal);
            float rockMix = std::clamp((slope - 0.18f) / 0.35f, 0.0f, 1.0f);
            XMFLOAT3 snow{0.92f, 0.95f, 1.0f};
            XMFLOAT3 rock{0.28f, 0.30f, 0.33f};
            XMFLOAT3 color{
                snow.x + (rock.x - snow.x) * rockMix,
                snow.y + (rock.y - snow.y) * rockMix,
                snow.z + (rock.z - snow.z) * rockMix,
            };
            if (h < 1.0f) {
                float valleyMix = std::clamp((1.0f - h) / 4.0f, 0.0f, 0.6f);
                XMFLOAT3 valley{0.35f, 0.48f, 0.52f};
                color.x += (valley.x - color.x) * valleyMix;
                color.y += (valley.y - color.y) * valleyMix;
                color.z += (valley.z - color.z) * valleyMix;
            }
            vertex.color = color;
            vertices.push_back(vertex);
        }
    }

    std::vector<uint32_t> indices;
    indices.reserve(static_cast<size_t>(cols - 1) * (rows - 1) * 6);
    for (int row = 0; row < rows - 1; ++row) {
        for (int col = 0; col < cols - 1; ++col) {
            uint32_t a = static_cast<uint32_t>(row * cols + col);
            uint32_t b = a + 1;
            uint32_t c = a + static_cast<uint32_t>(cols);
            uint32_t d = c + 1;
            indices.insert(indices.end(), {a, b, c, b, d, c});
        }
    }
    g_indexCount = static_cast<UINT>(indices.size());

    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &g_vertexBuffer))) {
        return false;
    }

    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    if (FAILED(g_device->CreateBuffer(&indexDesc, &indexData, &g_indexBuffer))) {
        return false;
    }

    D3D11_BUFFER_DESC constantDesc{};
    constantDesc.ByteWidth = sizeof(ConstantBuffer);
    constantDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    constantDesc.Usage = D3D11_USAGE_DYNAMIC;
    constantDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(g_device->CreateBuffer(&constantDesc, nullptr, &g_constantBuffer));
}


bool BuildRiver() {
    if (g_heights.empty()) {
        return false;
    }
    // Find the lowest point in each row: that is the river centreline.
    struct CentrePoint { float x; float z; float y; };
    std::vector<CentrePoint> centre;
    for (int py = 8; py < g_heightmapHeight - 4; py += 2) {
        int bestX = 0;
        float bestH = 1e9f;
        for (int px = 80; px < g_heightmapWidth - 80; ++px) {
            float h = SampleHeight(g_heights, g_heightmapWidth, g_heightmapHeight, px, py);
            if (h < bestH) {
                bestH = h;
                bestX = px;
            }
        }
        float x = -kWorldWidth * 0.5f + kWorldWidth * bestX / (g_heightmapWidth - 1);
        float z = kWorldDepth * 0.5f - kWorldDepth * py / (g_heightmapHeight - 1);
        centre.push_back({x, z, bestH});
    }
    // Smooth the centreline so the ribbon does not zigzag.
    for (int pass = 0; pass < 8; ++pass) {
        std::vector<CentrePoint> smoothed = centre;
        for (size_t i = 1; i + 1 < centre.size(); ++i) {
            smoothed[i].x = (centre[i - 1].x + centre[i].x * 2.0f + centre[i + 1].x) * 0.25f;
            smoothed[i].y = (centre[i - 1].y + centre[i].y * 2.0f + centre[i + 1].y) * 0.25f;
        }
        centre = smoothed;
    }
    g_riverStart = {centre.front().x, centre.front().y, centre.front().z};
    for (const auto& point : centre) {
        g_riverCentre.push_back({point.x, point.z});
    }
    // Water level: a little above the riverbed, never rising toward the south.
    float level = centre.front().y + 0.6f;
    for (auto& point : centre) {
        level = std::min(level, point.y + 0.6f);
        point.y = level;
    }

    // Resample the centreline with a Catmull-Rom spline so bends are curves,
    // not a polyline.
    {
        std::vector<CentrePoint> curve;
        auto catmullRom = [](float p0, float p1, float p2, float p3, float t) {
            float t2 = t * t;
            float t3 = t2 * t;
            return 0.5f * ((2.0f * p1) + (-p0 + p2) * t
                           + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                           + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
        };
        const int subdivisions = 4;
        for (size_t i = 0; i + 1 < centre.size(); ++i) {
            const CentrePoint& p0 = centre[i > 0 ? i - 1 : i];
            const CentrePoint& p1 = centre[i];
            const CentrePoint& p2 = centre[i + 1];
            const CentrePoint& p3 = centre[std::min(i + 2, centre.size() - 1)];
            for (int step = 0; step < subdivisions; ++step) {
                float t = static_cast<float>(step) / subdivisions;
                curve.push_back({catmullRom(p0.x, p1.x, p2.x, p3.x, t),
                                 catmullRom(p0.z, p1.z, p2.z, p3.z, t),
                                 catmullRom(p0.y, p1.y, p2.y, p3.y, t)});
            }
        }
        curve.push_back(centre.back());
        centre = curve;
    }

    // Width follows the valley: scan sideways from the centreline until
    // the terrain rises above the water, so wide, flat stretches get a
    // broad river and tight stretches stay narrow. Each bank is measured
    // separately, so the river is not always symmetric.
    auto terrainHeightAt = [](float worldX, float worldZ) {
        int px = static_cast<int>((worldX / kWorldWidth + 0.5f) * (g_heightmapWidth - 1));
        int py = static_cast<int>((0.5f - worldZ / kWorldDepth) * (g_heightmapHeight - 1));
        return SampleHeight(g_heights, g_heightmapWidth, g_heightmapHeight, px, py);
    };
    struct BankWidths { float left; float right; };
    std::vector<BankWidths> widths;
    widths.reserve(centre.size());
    for (size_t i = 0; i < centre.size(); ++i) {
        const CentrePoint& before = centre[i > 0 ? i - 1 : i];
        const CentrePoint& after = centre[std::min(i + 1, centre.size() - 1)];
        float dirX = after.x - before.x;
        float dirZ = after.z - before.z;
        float dirLength = std::sqrt(dirX * dirX + dirZ * dirZ);
        float perpX = dirLength > 0.0f ? -dirZ / dirLength : 1.0f;
        float perpZ = dirLength > 0.0f ? dirX / dirLength : 0.0f;
        auto bankDistance = [&](float sign) {
            for (float distance = 0.5f; distance <= 5.0f; distance += 0.1f) {
                float x = centre[i].x + perpX * sign * distance;
                float z = centre[i].z + perpZ * sign * distance;
                if (terrainHeightAt(x, z) > centre[i].y + 0.05f) {
                    // A little past the shoreline, pulled slightly back
                    // in, and kept within a sane range.
                    return std::clamp((distance + 0.2f) * 0.95f, 2.2f, 3.9f);
                }
            }
            return 3.9f;  // no bank found: use the widest width
        };
        widths.push_back({bankDistance(-1.0f), bankDistance(1.0f)});
    }
    // Smooth the widths along the river so the banks do not jump in and
    // out from one row to the next.
    for (int pass = 0; pass < 3; ++pass) {
        std::vector<BankWidths> smoothed = widths;
        const int radius = 24;
        for (size_t i = 0; i < widths.size(); ++i) {
            float left = 0.0f;
            float right = 0.0f;
            for (int offset = -radius; offset <= radius; ++offset) {
                int index = std::clamp(static_cast<int>(i) + offset, 0,
                                       static_cast<int>(widths.size()) - 1);
                left += widths[static_cast<size_t>(index)].left;
                right += widths[static_cast<size_t>(index)].right;
            }
            float count = static_cast<float>(2 * radius + 1);
            smoothed[i] = {left / count, right / count};
        }
        widths = smoothed;
    }

    const int columns = 7;  // enough vertices across for visible waves
    std::vector<Vertex> vertices;
    for (size_t i = 0; i < centre.size(); ++i) {
        float along = centre[i].z;
        // Offset the banks perpendicular to the flow, not just in x.
        const CentrePoint& before = centre[i > 0 ? i - 1 : i];
        const CentrePoint& after = centre[std::min(i + 1, centre.size() - 1)];
        float dirX = after.x - before.x;
        float dirZ = after.z - before.z;
        float dirLength = std::sqrt(dirX * dirX + dirZ * dirZ);
        float perpX = dirLength > 0.0f ? -dirZ / dirLength : 1.0f;
        float perpZ = dirLength > 0.0f ? dirX / dirLength : 0.0f;
        for (int column = 0; column < columns; ++column) {
            float across = -1.0f + 2.0f * column / (columns - 1);
            float sideWidth = across < 0.0f ? widths[i].left : widths[i].right;
            Vertex vertex{};
            vertex.position = {centre[i].x + perpX * across * sideWidth, centre[i].y,
                               centre[i].z + perpZ * across * sideWidth};
            vertex.normal = {0.0f, 1.0f, 0.0f};
            vertex.color = {across, along, 0.0f};
            vertices.push_back(vertex);
        }
    }
    std::vector<uint32_t> indices;
    for (size_t i = 0; i + 1 < centre.size(); ++i) {
        for (int column = 0; column + 1 < columns; ++column) {
            uint32_t a = static_cast<uint32_t>(i * columns + column);
            uint32_t b = a + 1;
            uint32_t c = a + static_cast<uint32_t>(columns);
            uint32_t d = c + 1;
            indices.insert(indices.end(), {a, b, c, b, d, c});
        }
    }
    g_riverIndexCount = static_cast<UINT>(indices.size());

    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &g_riverVertexBuffer))) {
        return false;
    }
    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    if (FAILED(g_device->CreateBuffer(&indexDesc, &indexData, &g_riverIndexBuffer))) {
        return false;
    }

    D3D11_BLEND_DESC blendDesc{};
    blendDesc.RenderTarget[0].BlendEnable = TRUE;
    blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(g_device->CreateBlendState(&blendDesc, &g_waterBlendState))) {
        return false;
    }
    D3D11_DEPTH_STENCIL_DESC depthDesc{};
    depthDesc.DepthEnable = TRUE;
    depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    depthDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    return SUCCEEDED(g_device->CreateDepthStencilState(&depthDesc, &g_waterDepthState));
}



float TerrainHeightAt(float worldX, float worldZ) {
    int px = static_cast<int>((worldX / kWorldWidth + 0.5f) * (g_heightmapWidth - 1));
    int py = static_cast<int>((0.5f - worldZ / kWorldDepth) * (g_heightmapHeight - 1));
    return SampleHeight(g_heights, g_heightmapWidth, g_heightmapHeight, px, py);
}

bool BuildPlayer() {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    const int segments = 10;
    auto addCone = [&](float baseY, float radius, float height, XMFLOAT3 color) {
        uint32_t base = static_cast<uint32_t>(vertices.size());
        for (int i = 0; i < segments; ++i) {
            float angle = 6.2831853f * i / segments;
            Vertex vertex{};
            vertex.position = {std::cos(angle) * radius, baseY, std::sin(angle) * radius};
            vertex.normal = {std::cos(angle) * 0.7f, 0.7f, std::sin(angle) * 0.7f};
            vertex.color = color;
            vertices.push_back(vertex);
        }
        Vertex apex{};
        apex.position = {0.0f, baseY + height, 0.0f};
        apex.normal = {0.0f, 1.0f, 0.0f};
        apex.color = color;
        vertices.push_back(apex);
        for (int i = 0; i < segments; ++i) {
            indices.insert(indices.end(),
                           {base + static_cast<uint32_t>(i),
                            base + static_cast<uint32_t>((i + 1) % segments),
                            base + static_cast<uint32_t>(segments)});
        }
    };
    auto addCylinder = [&](float baseY, float radius, float height, XMFLOAT3 color) {
        uint32_t base = static_cast<uint32_t>(vertices.size());
        for (int ring = 0; ring < 2; ++ring) {
            for (int i = 0; i < segments; ++i) {
                float angle = 6.2831853f * i / segments;
                Vertex vertex{};
                vertex.position = {std::cos(angle) * radius, baseY + ring * height,
                                   std::sin(angle) * radius};
                vertex.normal = {std::cos(angle), 0.0f, std::sin(angle)};
                vertex.color = color;
                vertices.push_back(vertex);
            }
        }
        for (int i = 0; i < segments; ++i) {
            uint32_t a = base + i;
            uint32_t b = base + (i + 1) % segments;
            uint32_t c = a + segments;
            uint32_t d = b + segments;
            indices.insert(indices.end(), {a, c, b, b, c, d});
        }
    };
    auto addSphere = [&](float centreY, float radius, XMFLOAT3 color) {
        const int rings = 6;
        uint32_t base = static_cast<uint32_t>(vertices.size());
        for (int ring = 0; ring <= rings; ++ring) {
            float phi = 3.14159265f * ring / rings;
            for (int i = 0; i < segments; ++i) {
                float theta = 6.2831853f * i / segments;
                XMFLOAT3 normal{std::sin(phi) * std::cos(theta), std::cos(phi),
                                std::sin(phi) * std::sin(theta)};
                Vertex vertex{};
                vertex.position = {normal.x * radius, centreY + normal.y * radius,
                                   normal.z * radius};
                vertex.normal = normal;
                vertex.color = color;
                vertices.push_back(vertex);
            }
        }
        for (int ring = 0; ring < rings; ++ring) {
            for (int i = 0; i < segments; ++i) {
                uint32_t a = base + ring * segments + i;
                uint32_t b = base + ring * segments + (i + 1) % segments;
                uint32_t c = a + segments;
                uint32_t d = b + segments;
                indices.insert(indices.end(), {a, c, b, b, c, d});
            }
        }
    };
    // Coat, red scarf, head, and hat. Facing +Z.
    addCone(0.0f, 0.42f, 1.15f, {0.20f, 0.32f, 0.48f});
    addCylinder(1.08f, 0.30f, 0.22f, {0.78f, 0.16f, 0.16f});
    addSphere(1.52f, 0.30f, {0.92f, 0.76f, 0.62f});
    addCylinder(1.72f, 0.42f, 0.06f, {0.35f, 0.22f, 0.14f});
    addCone(1.76f, 0.30f, 0.34f, {0.42f, 0.27f, 0.17f});
    g_playerIndexCount = static_cast<UINT>(indices.size());

    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &g_playerVertexBuffer))) {
        return false;
    }
    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    return SUCCEEDED(g_device->CreateBuffer(&indexDesc, &indexData, &g_playerIndexBuffer));
}

bool BuildTrees() {
    auto terrainHeightAt = [](float worldX, float worldZ) {
        int px = static_cast<int>((worldX / kWorldWidth + 0.5f) * (g_heightmapWidth - 1));
        int py = static_cast<int>((0.5f - worldZ / kWorldDepth) * (g_heightmapHeight - 1));
        return SampleHeight(g_heights, g_heightmapWidth, g_heightmapHeight, px, py);
    };
    // Deterministic pseudo-random numbers so the forest is the same every run.
    uint32_t seed = 123456789u;
    auto random01 = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>((seed >> 8) & 0xffff) / 65535.0f;
    };

    std::vector<XMFLOAT2> placed;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    const int segments = 8;
    auto addCone = [&](float cx, float baseY, float cz, float radius, float height,
                       XMFLOAT3 color, float rotation) {
        uint32_t base = static_cast<uint32_t>(vertices.size());
        for (int i = 0; i < segments; ++i) {
            float angle = rotation + 6.2831853f * i / segments;
            Vertex vertex{};
            vertex.position = {cx + std::cos(angle) * radius, baseY,
                               cz + std::sin(angle) * radius};
            vertex.normal = {std::cos(angle) * 0.7f, 0.7f, std::sin(angle) * 0.7f};
            vertex.color = color;
            vertices.push_back(vertex);
        }
        Vertex apex{};
        apex.position = {cx, baseY + height, cz};
        apex.normal = {0.0f, 1.0f, 0.0f};
        apex.color = color;
        vertices.push_back(apex);
        uint32_t apexIndex = base + segments;
        for (int i = 0; i < segments; ++i) {
            uint32_t a = base + i;
            uint32_t b = base + (i + 1) % segments;
            indices.insert(indices.end(), {a, b, apexIndex});
        }
    };

    int attempts = 0;
    while (placed.size() < 380 && attempts < 8000) {
        ++attempts;
        float x = -58.0f + random01() * 116.0f;
        float z = -43.0f + random01() * 86.0f;
        float y = terrainHeightAt(x, z);
        if (y < 0.5f || y > 22.0f) {
            continue;
        }
        float slopeX = terrainHeightAt(x + 1.5f, z) - terrainHeightAt(x - 1.5f, z);
        float slopeZ = terrainHeightAt(x, z + 1.5f) - terrainHeightAt(x, z - 1.5f);
        if (std::sqrt(slopeX * slopeX + slopeZ * slopeZ) > 2.2f) {
            continue;  // too steep for trees
        }
        bool nearRiver = false;
        for (const auto& point : g_riverCentre) {
            float dx = x - point.x;
            float dz = z - point.y;
            if (dx * dx + dz * dz < 36.0f) {
                nearRiver = true;
                break;
            }
        }
        if (nearRiver) {
            continue;
        }
        // Keep the gates visible: no trees right beside them.
        const float gateSpots[3][2] = {{-1.6f, -26.0f}, {-38.0f, 8.0f}, {7.8f, 30.0f}};
        bool nearGate = false;
        for (const auto& spot : gateSpots) {
            float gx = x - spot[0];
            float gz = z - spot[1];
            if (gx * gx + gz * gz < 64.0f) {
                nearGate = true;
                break;
            }
        }
        if (nearGate) {
            continue;
        }
        bool tooClose = false;
        for (const auto& point : placed) {
            float dx = x - point.x;
            float dz = z - point.y;
            if (dx * dx + dz * dz < 10.0f) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) {
            continue;
        }
        placed.push_back({x, z});
        float scale = 0.8f + random01() * 0.7f;
        float rotation = random01() * 6.2831853f;
        float green = 0.16f + random01() * 0.10f;
        XMFLOAT3 foliage{green * 0.55f, green, green * 0.75f};
        XMFLOAT3 snow{0.88f, 0.92f, 0.97f};
        // Trunk, three foliage layers, and a snow cap.
        addCone(x, y - 0.2f, z, 0.22f * scale, 1.6f * scale, {0.30f, 0.20f, 0.13f}, rotation);
        addCone(x, y + 0.9f * scale, z, 1.55f * scale, 2.6f * scale, foliage, rotation);
        addCone(x, y + 2.2f * scale, z, 1.20f * scale, 2.4f * scale, foliage, rotation + 0.4f);
        addCone(x, y + 3.5f * scale, z, 0.82f * scale, 2.2f * scale, foliage, rotation + 0.8f);
        addCone(x, y + 4.9f * scale, z, 0.42f * scale, 1.1f * scale, snow, rotation);
    }
    g_treeIndexCount = static_cast<UINT>(indices.size());

    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &g_treeVertexBuffer))) {
        return false;
    }
    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    return SUCCEEDED(g_device->CreateBuffer(&indexDesc, &indexData, &g_treeIndexBuffer));
}


bool BuildRocks() {
    auto terrainHeightAt = [](float worldX, float worldZ) {
        int px = static_cast<int>((worldX / kWorldWidth + 0.5f) * (g_heightmapWidth - 1));
        int py = static_cast<int>((0.5f - worldZ / kWorldDepth) * (g_heightmapHeight - 1));
        return SampleHeight(g_heights, g_heightmapWidth, g_heightmapHeight, px, py);
    };
    uint32_t seed = 987654321u;
    auto random01 = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>((seed >> 8) & 0xffff) / 65535.0f;
    };

    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    auto addRock = [&](float cx, float cy, float cz, float radius) {
        // A jittered sphere, flattened, with flat facets and snow on top.
        const int rings = 5;
        const int segments = 7;
        std::vector<XMFLOAT3> points;
        for (int ring = 0; ring <= rings; ++ring) {
            float phi = 3.14159265f * ring / rings;  // 0 top, pi bottom
            for (int seg = 0; seg < segments; ++seg) {
                float theta = 6.2831853f * seg / segments;
                float jitter = 0.75f + random01() * 0.5f;
                points.push_back({
                    cx + std::sin(phi) * std::cos(theta) * radius * jitter,
                    cy + std::cos(phi) * radius * 0.72f * jitter,
                    cz + std::sin(phi) * std::sin(theta) * radius * jitter});
            }
        }
        auto addTriangle = [&](XMFLOAT3 a, XMFLOAT3 b, XMFLOAT3 c) {
            XMVECTOR ab = XMVectorSubtract(XMLoadFloat3(&b), XMLoadFloat3(&a));
            XMVECTOR ac = XMVectorSubtract(XMLoadFloat3(&c), XMLoadFloat3(&a));
            XMVECTOR normal = XMVector3Normalize(XMVector3Cross(ab, ac));
            XMFLOAT3 n;
            XMStoreFloat3(&n, normal);
            float grey = 0.30f + random01() * 0.12f;
            XMFLOAT3 rock{ grey, grey * 1.02f, grey * 1.10f };
            XMFLOAT3 snow{0.88f, 0.92f, 0.97f};
            float snowMix = std::clamp((n.y - 0.45f) / 0.4f, 0.0f, 1.0f);
            XMFLOAT3 color{
                rock.x + (snow.x - rock.x) * snowMix,
                rock.y + (snow.y - rock.y) * snowMix,
                rock.z + (snow.z - rock.z) * snowMix};
            uint32_t base = static_cast<uint32_t>(vertices.size());
            for (const XMFLOAT3& point : {a, b, c}) {
                Vertex vertex{};
                vertex.position = point;
                vertex.normal = n;
                vertex.color = color;
                vertices.push_back(vertex);
            }
            indices.insert(indices.end(), {base, base + 1, base + 2});
        };
        for (int ring = 0; ring < rings; ++ring) {
            for (int seg = 0; seg < segments; ++seg) {
                int next = (seg + 1) % segments;
                XMFLOAT3 a = points[ring * segments + seg];
                XMFLOAT3 b = points[ring * segments + next];
                XMFLOAT3 c = points[(ring + 1) * segments + seg];
                XMFLOAT3 d = points[(ring + 1) * segments + next];
                addTriangle(a, b, c);
                addTriangle(b, d, c);
            }
        }
    };

    // Rounded rocks along the river banks.
    for (int i = 0; i < 70; ++i) {
        size_t index = static_cast<size_t>(random01() * (g_riverCentre.size() - 1));
        float side = random01() < 0.5f ? -1.0f : 1.0f;
        float x = g_riverCentre[index].x + side * (3.8f + random01() * 2.5f);
        float z = g_riverCentre[index].y + (random01() - 0.5f) * 3.0f;
        float radius = 0.35f + random01() * 0.9f;
        addRock(x, terrainHeightAt(x, z) - radius * 0.1f, z, radius);
    }
    // Angular rocks below the north cliff and around the waterfall.
    for (int i = 0; i < 35; ++i) {
        float x = g_riverStart.x + (random01() - 0.5f) * 26.0f;
        float z = g_riverStart.z - random01() * 10.0f;
        float radius = 0.35f + random01() * 0.8f;
        addRock(x, terrainHeightAt(x, z) - radius * 0.15f, z, radius);
    }
    // Half-buried rocks on the forest slopes.
    for (int i = 0; i < 45; ++i) {
        float x = -56.0f + random01() * 112.0f;
        float z = -42.0f + random01() * 84.0f;
        float y = terrainHeightAt(x, z);
        if (y < 1.0f || y > 24.0f) {
            continue;
        }
        float radius = 0.4f + random01() * 1.1f;
        addRock(x, y + radius * 0.1f, z, radius);
    }
    g_rockIndexCount = static_cast<UINT>(indices.size());

    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &g_rockVertexBuffer))) {
        return false;
    }
    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    return SUCCEEDED(g_device->CreateBuffer(&indexDesc, &indexData, &g_rockIndexBuffer));
}


bool BuildStructures() {
    // Bridge crossing near the middle of the river.
    size_t bridgeIndex = 0;
    float bestDistance = 1e9f;
    for (size_t i = 0; i < g_riverCentre.size(); ++i) {
        float distance = std::abs(g_riverCentre[i].y);
        if (distance < bestDistance) {
            bestDistance = distance;
            bridgeIndex = i;
        }
    }
    float riverX = g_riverCentre[bridgeIndex].x;
    float bridgeZ = g_riverCentre[bridgeIndex].y;
    float westY = TerrainHeightAt(riverX - 7.0f, bridgeZ);
    float eastY = TerrainHeightAt(riverX + 7.0f, bridgeZ);
    float bridgeY = std::max(westY, eastY) + 0.4f;
    g_bridgeCentre = {riverX, bridgeY, bridgeZ};
    g_deckPosition = {riverX + 16.0f, TerrainHeightAt(riverX + 16.0f, bridgeZ), bridgeZ};
    // Three sluice gates: south shallows, high western forest, near the plunge pool.
    auto riverPointNearZ = [&](float targetZ) {
        XMFLOAT2 best = g_riverCentre.front();
        for (const auto& point : g_riverCentre) {
            if (std::abs(point.y - targetZ) < std::abs(best.y - targetZ)) {
                best = point;
            }
        }
        return best;
    };
    XMFLOAT2 south = riverPointNearZ(-26.0f);
    XMFLOAT2 north = riverPointNearZ(30.0f);
    // Gates sit on the west bank with their channel running down to the river,
    // sunk into the slope so they do not float.
    // River gates stand in the middle of the river, board across the flow,
    // channel pointing downstream (south).
    g_gates[0].position = {south.x, TerrainHeightAt(south.x, south.y) + 0.1f, south.y};
    g_gates[0].yaw = 3.14159265f;
    g_gates[1].position = {-38.0f, TerrainHeightAt(-38.0f, 8.0f) - 0.7f, 8.0f};
    g_gates[1].yaw = 1.9f;
    g_gates[2].position = {north.x, TerrainHeightAt(north.x, north.y) + 0.1f, north.y};
    g_gates[2].yaw = 3.14159265f;

    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    auto addBox = [&](XMFLOAT3 centre, XMFLOAT3 size, XMFLOAT3 color,
                      XMMATRIX transform = XMMatrixIdentity()) {
        const XMFLOAT3 corners[8] = {
            {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f},
            {0.5f, 0.5f, -0.5f},   {-0.5f, 0.5f, -0.5f},
            {-0.5f, -0.5f, 0.5f},  {0.5f, -0.5f, 0.5f},
            {0.5f, 0.5f, 0.5f},    {-0.5f, 0.5f, 0.5f}};
        const int faces[6][4] = {{0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7},
                                 {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}};
        const XMFLOAT3 normals[6] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0},
                                     {1, 0, 0},  {0, 1, 0}, {0, -1, 0}};
        for (int face = 0; face < 6; ++face) {
            uint32_t base = static_cast<uint32_t>(vertices.size());
            XMVECTOR normal = XMVector3TransformNormal(XMLoadFloat3(&normals[face]), transform);
            XMFLOAT3 n;
            XMStoreFloat3(&n, XMVector3Normalize(normal));
            for (int corner = 0; corner < 4; ++corner) {
                XMFLOAT3 local = corners[faces[face][corner]];
                XMFLOAT3 point{centre.x + local.x * size.x,
                               centre.y + local.y * size.y,
                               centre.z + local.z * size.z};
                XMVECTOR transformed = XMVector3TransformCoord(XMLoadFloat3(&point), transform);
                Vertex vertex{};
                XMStoreFloat3(&vertex.position, transformed);
                vertex.normal = n;
                vertex.color = color;
                vertices.push_back(vertex);
            }
            indices.insert(indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
        }
    };
    XMFLOAT3 wood{0.45f, 0.32f, 0.20f};
    XMFLOAT3 darkWood{0.32f, 0.22f, 0.14f};
    XMFLOAT3 snow{0.88f, 0.92f, 0.97f};

    // Support posts on both banks.
    addBox({riverX - 7.0f, bridgeY - 1.2f, bridgeZ - 1.1f}, {0.35f, 2.8f, 0.35f}, darkWood);
    addBox({riverX - 7.0f, bridgeY - 1.2f, bridgeZ + 1.1f}, {0.35f, 2.8f, 0.35f}, darkWood);
    addBox({riverX + 7.0f, bridgeY - 1.2f, bridgeZ - 1.1f}, {0.35f, 2.8f, 0.35f}, darkWood);
    addBox({riverX + 7.0f, bridgeY - 1.2f, bridgeZ + 1.1f}, {0.35f, 2.8f, 0.35f}, darkWood);

    // Viewing deck on the east bank, beside a large ancient tree.
    float deckY = g_deckPosition.y + 0.5f;
    for (int i = 0; i < 7; ++i) {
        addBox({g_deckPosition.x - 3.0f + i * 1.0f, deckY, g_deckPosition.z},
               {0.92f, 0.18f, 5.0f}, i % 2 ? wood : darkWood);
    }
    addBox({g_deckPosition.x, deckY + 0.12f, g_deckPosition.z}, {6.6f, 0.06f, 4.6f}, snow);
    for (float dx : {-3.2f, 3.2f}) {
        for (float dz : {-2.4f, 2.4f}) {
            addBox({g_deckPosition.x + dx, deckY - 0.8f, g_deckPosition.z + dz},
                   {0.3f, 1.8f, 0.3f}, darkWood);
            addBox({g_deckPosition.x + dx, deckY + 0.55f, g_deckPosition.z + dz},
                   {0.14f, 1.1f, 0.14f}, darkWood);
        }
    }
    // Railing on the river side and the north side.
    addBox({g_deckPosition.x - 3.2f, deckY + 1.05f, g_deckPosition.z},
           {0.12f, 0.12f, 5.0f}, darkWood);
    addBox({g_deckPosition.x, deckY + 1.05f, g_deckPosition.z + 2.4f},
           {6.6f, 0.12f, 0.12f}, darkWood);

    // Waterwheel supports beside the bridge, in a narrow side channel.
    g_wheelPosition = {riverX - 9.5f, bridgeY + 1.6f, bridgeZ + 4.5f};
    for (float side : {-0.9f, 0.9f}) {
        addBox({g_wheelPosition.x + side, g_wheelPosition.y - 1.8f, g_wheelPosition.z},
               {0.35f, 4.2f, 0.35f}, darkWood);
    }
    addBox({g_wheelPosition.x, g_wheelPosition.y, g_wheelPosition.z},
           {2.4f, 0.35f, 0.35f}, darkWood);
    // Channel walls guiding water to the wheel.
    addBox({g_wheelPosition.x - 1.6f, g_wheelPosition.y - 2.6f, g_wheelPosition.z + 2.0f},
           {0.3f, 1.2f, 7.0f}, wood);
    addBox({g_wheelPosition.x + 1.6f, g_wheelPosition.y - 2.6f, g_wheelPosition.z + 2.0f},
           {0.3f, 1.2f, 7.0f}, wood);

    // Ancient tree: thick trunk and broad layered foliage with snow.
    float treeX = g_deckPosition.x + 4.5f;
    float treeZ = g_deckPosition.z + 1.5f;
    float treeY = TerrainHeightAt(treeX, treeZ);
    addBox({treeX, treeY + 2.2f, treeZ}, {1.1f, 4.8f, 1.1f}, {0.30f, 0.20f, 0.13f});
    const int segments = 9;
    auto addCone = [&](float baseY, float radius, float height, XMFLOAT3 color) {
        uint32_t base = static_cast<uint32_t>(vertices.size());
        for (int i = 0; i < segments; ++i) {
            float angle = 6.2831853f * i / segments;
            Vertex vertex{};
            vertex.position = {treeX + std::cos(angle) * radius, baseY,
                               treeZ + std::sin(angle) * radius};
            vertex.normal = {std::cos(angle) * 0.7f, 0.7f, std::sin(angle) * 0.7f};
            vertex.color = color;
            vertices.push_back(vertex);
        }
        Vertex apex{};
        apex.position = {treeX, baseY + height, treeZ};
        apex.normal = {0.0f, 1.0f, 0.0f};
        apex.color = color;
        vertices.push_back(apex);
        for (int i = 0; i < segments; ++i) {
            indices.insert(indices.end(),
                           {base + static_cast<uint32_t>(i),
                            base + static_cast<uint32_t>((i + 1) % segments),
                            base + static_cast<uint32_t>(segments)});
        }
    };
    XMFLOAT3 foliage{0.10f, 0.22f, 0.16f};
    addCone(treeY + 3.6f, 3.4f, 4.2f, foliage);
    addCone(treeY + 6.0f, 2.6f, 3.8f, foliage);
    addCone(treeY + 8.4f, 1.7f, 3.4f, foliage);
    addCone(treeY + 10.6f, 0.8f, 1.6f, snow);

    g_structureIndexCount = static_cast<UINT>(indices.size());
    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &g_structureVertexBuffer))) {
        return false;
    }
    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    return SUCCEEDED(g_device->CreateBuffer(&indexDesc, &indexData, &g_structureIndexBuffer));
}


bool BuildWaterwheel() {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    auto addBox = [&](XMFLOAT3 centre, XMFLOAT3 size, XMFLOAT3 color, float angleX) {
        XMMATRIX transform = XMMatrixRotationX(angleX);
        const XMFLOAT3 corners[8] = {
            {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f},
            {0.5f, 0.5f, -0.5f},   {-0.5f, 0.5f, -0.5f},
            {-0.5f, -0.5f, 0.5f},  {0.5f, -0.5f, 0.5f},
            {0.5f, 0.5f, 0.5f},    {-0.5f, 0.5f, 0.5f}};
        const int faces[6][4] = {{0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7},
                                 {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}};
        const XMFLOAT3 normals[6] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0},
                                     {1, 0, 0},  {0, 1, 0}, {0, -1, 0}};
        for (int face = 0; face < 6; ++face) {
            uint32_t base = static_cast<uint32_t>(vertices.size());
            XMVECTOR normal = XMVector3TransformNormal(XMLoadFloat3(&normals[face]), transform);
            XMFLOAT3 n;
            XMStoreFloat3(&n, XMVector3Normalize(normal));
            for (int corner = 0; corner < 4; ++corner) {
                XMFLOAT3 local = corners[faces[face][corner]];
                XMFLOAT3 point{centre.x + local.x * size.x,
                               centre.y + local.y * size.y,
                               centre.z + local.z * size.z};
                XMVECTOR transformed = XMVector3TransformCoord(XMLoadFloat3(&point), transform);
                Vertex vertex{};
                XMStoreFloat3(&vertex.position, transformed);
                vertex.normal = n;
                vertex.color = color;
                vertices.push_back(vertex);
            }
            indices.insert(indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
        }
    };
    XMFLOAT3 wood{0.45f, 0.32f, 0.20f};
    XMFLOAT3 darkWood{0.32f, 0.22f, 0.14f};
    XMFLOAT3 snow{0.88f, 0.92f, 0.97f};
    // Two rims, spokes, and paddles. The wheel turns around the X axis,
    // with its disc parallel to the flow.
    const int spokes = 8;
    const float radius = 2.3f;
    for (float side : {-0.75f, 0.75f}) {
        for (int i = 0; i < spokes; ++i) {
            float angle = 6.2831853f * i / spokes;
            addBox({side, std::cos(angle) * radius, std::sin(angle) * radius},
                   {0.22f, 0.30f, 1.85f}, wood, -angle);
            addBox({side, std::cos(angle) * radius * 0.5f, std::sin(angle) * radius * 0.5f},
                   {0.18f, radius, 0.18f}, darkWood, -angle);
        }
    }
    for (int i = 0; i < spokes; ++i) {
        float angle = 6.2831853f * i / spokes;
        addBox({0.0f, std::cos(angle) * radius, std::sin(angle) * radius},
               {1.7f, 0.14f, 0.85f}, i % 2 ? wood : darkWood, -angle);
        addBox({0.0f, std::cos(angle) * (radius + 0.12f), std::sin(angle) * (radius + 0.12f)},
               {1.7f, 0.10f, 0.5f}, snow, -angle);
    }
    g_wheelIndexCount = static_cast<UINT>(indices.size());
    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &g_wheelVertexBuffer))) {
        return false;
    }
    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    return SUCCEEDED(g_device->CreateBuffer(&indexDesc, &indexData, &g_wheelIndexBuffer));
}


namespace {
bool CreateMeshBuffers(const std::vector<Vertex>& vertices,
                       const std::vector<uint32_t>& indices,
                       ComPtr<ID3D11Buffer>& vertexBuffer,
                       ComPtr<ID3D11Buffer>& indexBuffer, UINT& indexCount) {
    indexCount = static_cast<UINT>(indices.size());
    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &vertexBuffer))) {
        return false;
    }
    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    return SUCCEEDED(g_device->CreateBuffer(&indexDesc, &indexData, &indexBuffer));
}

void AddBox(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices,
            XMFLOAT3 centre, XMFLOAT3 size, XMFLOAT3 color) {
    const XMFLOAT3 corners[8] = {
        {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f},
        {0.5f, 0.5f, -0.5f},   {-0.5f, 0.5f, -0.5f},
        {-0.5f, -0.5f, 0.5f},  {0.5f, -0.5f, 0.5f},
        {0.5f, 0.5f, 0.5f},    {-0.5f, 0.5f, 0.5f}};
    const int faces[6][4] = {{0, 1, 2, 3}, {5, 4, 7, 6}, {4, 0, 3, 7},
                             {1, 5, 6, 2}, {3, 2, 6, 7}, {4, 5, 1, 0}};
    const XMFLOAT3 normals[6] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0},
                                 {1, 0, 0},  {0, 1, 0}, {0, -1, 0}};
    for (int face = 0; face < 6; ++face) {
        uint32_t base = static_cast<uint32_t>(vertices.size());
        for (int corner = 0; corner < 4; ++corner) {
            XMFLOAT3 local = corners[faces[face][corner]];
            Vertex vertex{};
            vertex.position = {centre.x + local.x * size.x, centre.y + local.y * size.y,
                               centre.z + local.z * size.z};
            vertex.normal = normals[face];
            vertex.color = color;
            vertices.push_back(vertex);
        }
        indices.insert(indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2});
    }
}
}  // namespace

bool BuildBridge() {
    // Local coordinates: origin at the west pivot, deck extending toward +X.
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    XMFLOAT3 wood{0.45f, 0.32f, 0.20f};
    XMFLOAT3 darkWood{0.32f, 0.22f, 0.14f};
    for (int i = 0; i < 12; ++i) {
        float x = 0.5f + i * 1.18f;
        AddBox(vertices, indices, {x, 0.0f, 0.0f}, {1.05f, 0.18f, 2.6f},
               i % 2 ? wood : darkWood);
    }
    for (float side : {-1.25f, 1.25f}) {
        AddBox(vertices, indices, {7.0f, 0.55f, side}, {14.0f, 0.12f, 0.12f}, darkWood);
        for (int i = 0; i < 6; ++i) {
            AddBox(vertices, indices, {1.0f + i * 2.4f, 0.3f, side},
                   {0.12f, 0.7f, 0.12f}, darkWood);
        }
    }
    return CreateMeshBuffers(vertices, indices, g_bridgeVertexBuffer, g_bridgeIndexBuffer,
                             g_bridgeIndexCount);
}


bool BuildStreams() {
    // A narrow stream from each gate's flume down to the river, following
    // the slope. The forest gate's stream winds east across the hillside.
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    auto riverPointNearZ = [&](float targetZ) {
        XMFLOAT2 best = g_riverCentre.front();
        for (const auto& point : g_riverCentre) {
            if (std::abs(point.y - targetZ) < std::abs(best.y - targetZ)) {
                best = point;
            }
        }
        return best;
    };
    for (const auto& gate : g_gates) {
        if (gate.yaw > 3.0f) {
            continue;  // river gates already stand in the river
        }
        XMFLOAT2 mouth = riverPointNearZ(gate.position.z - 7.0f);
        // Path: flume end, then a gentle S-curve to the river bank.
        std::vector<XMFLOAT2> path;
        float startX = gate.position.x + std::sin(gate.yaw) * 5.5f;
        float startZ = gate.position.z + std::cos(gate.yaw) * 5.5f;
        float endX = mouth.x - 1.0f;
        float endZ = mouth.y;
        const int segments = 28;
        for (int i = 0; i <= segments; ++i) {
            float t = static_cast<float>(i) / segments;
            float x = startX + (endX - startX) * t;
            float bend = std::sin(t * 3.14159265f) * 3.0f;
            float z = startZ + (endZ - startZ) * t + bend * (endX - startX > 12.0f ? 1.0f : 0.0f);
            path.push_back({x, z});
        }
        // Heights follow the terrain but never flow uphill.
        std::vector<float> heights;
        float running = 1e9f;
        for (const auto& point : path) {
            float y = TerrainHeightAt(point.x, point.y) + 0.22f;
            running = std::min(running, y);
            heights.push_back(running);
        }
        uint32_t base = static_cast<uint32_t>(vertices.size());
        for (size_t i = 0; i < path.size(); ++i) {
            size_t prev = i == 0 ? 0 : i - 1;
            size_t next = std::min(i + 1, path.size() - 1);
            float dx = path[next].x - path[prev].x;
            float dz = path[next].y - path[prev].y;
            float length = std::max(0.001f, std::sqrt(dx * dx + dz * dz));
            float perpX = -dz / length;
            float perpZ = dx / length;
            const float halfWidth = 0.85f;
            for (float side : {-1.0f, 1.0f}) {
                Vertex vertex{};
                vertex.position = {path[i].x + perpX * halfWidth * side, heights[i],
                                   path[i].y + perpZ * halfWidth * side};
                vertex.normal = {0.0f, 1.0f, 0.0f};
                vertex.color = {0.28f, 0.55f, 0.72f};
                vertices.push_back(vertex);
            }
        }
        for (size_t i = 0; i + 1 < path.size(); ++i) {
            uint32_t a = base + static_cast<uint32_t>(i * 2);
            // Winding matches the terrain (geometric normal up), so the
            // stream is not back-face culled when seen from above.
            indices.insert(indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
        }
    }
    return CreateMeshBuffers(vertices, indices, g_streamVertexBuffer, g_streamIndexBuffer,
                             g_streamIndexCount);
}

bool BuildGates() {
    XMFLOAT3 wood{0.45f, 0.32f, 0.20f};
    XMFLOAT3 darkWood{0.32f, 0.22f, 0.14f};
    XMFLOAT3 snow{0.88f, 0.92f, 0.97f};
    // Frame: two posts, a top beam, and a small channel.
    std::vector<Vertex> frameVertices;
    std::vector<uint32_t> frameIndices;
    AddBox(frameVertices, frameIndices, {-1.1f, 1.1f, 0.0f}, {0.35f, 2.6f, 0.35f}, darkWood);
    AddBox(frameVertices, frameIndices, {1.1f, 1.1f, 0.0f}, {0.35f, 2.6f, 0.35f}, darkWood);
    AddBox(frameVertices, frameIndices, {0.0f, 2.5f, 0.0f}, {2.9f, 0.35f, 0.45f}, wood);
    AddBox(frameVertices, frameIndices, {0.0f, 2.75f, 0.0f}, {2.9f, 0.12f, 0.5f}, snow);
    // Stone platform the gate stands on, embedded in the slope.
    XMFLOAT3 stone{0.38f, 0.40f, 0.44f};
    AddBox(frameVertices, frameIndices, {0.0f, -0.35f, 0.6f}, {3.8f, 0.9f, 4.6f}, stone);
    AddBox(frameVertices, frameIndices, {0.0f, 0.16f, 0.6f}, {3.8f, 0.14f, 4.6f}, snow);
    // Channel running from the gate toward the river (+Z local).
    AddBox(frameVertices, frameIndices, {-1.5f, 0.85f, 3.2f}, {0.3f, 0.9f, 6.4f}, wood);
    AddBox(frameVertices, frameIndices, {1.5f, 0.85f, 3.2f}, {0.3f, 0.9f, 6.4f}, wood);
    AddBox(frameVertices, frameIndices, {0.0f, 0.55f, 3.2f}, {2.7f, 0.18f, 6.4f},
           {0.25f, 0.55f, 0.72f});
    // Posts holding the flume up where the slope falls away.
    AddBox(frameVertices, frameIndices, {-1.3f, -0.2f, 5.6f}, {0.28f, 1.6f, 0.28f}, wood);
    AddBox(frameVertices, frameIndices, {1.3f, -0.2f, 5.6f}, {0.28f, 1.6f, 0.28f}, wood);
    // Small pond behind the gate (-Z local).
    AddBox(frameVertices, frameIndices, {0.0f, 0.30f, -2.6f}, {3.4f, 0.16f, 3.2f},
           {0.35f, 0.58f, 0.72f});
    if (!CreateMeshBuffers(frameVertices, frameIndices, g_gateFrameVertexBuffer,
                           g_gateFrameIndexBuffer, g_gateFrameIndexCount)) {
        return false;
    }
    // Board: rises when the gate opens.
    std::vector<Vertex> boardVertices;
    std::vector<uint32_t> boardIndices;
    for (int i = 0; i < 4; ++i) {
        AddBox(boardVertices, boardIndices, {0.0f, 0.35f + i * 0.42f, 0.0f},
               {2.0f, 0.38f, 0.16f}, i % 2 ? wood : darkWood);
    }
    AddBox(boardVertices, boardIndices, {0.0f, 1.05f, 0.14f}, {0.22f, 2.0f, 0.12f}, darkWood);
    return CreateMeshBuffers(boardVertices, boardIndices, g_gateBoardVertexBuffer,
                             g_gateBoardIndexBuffer, g_gateBoardIndexCount);
}


bool BuildHud() {
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = sizeof(Vertex) * 20000;
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    return SUCCEEDED(g_device->CreateBuffer(&desc, nullptr, &g_hudVertexBuffer));
}

void DrawHud() {
    // 5x7 pixel font for the few letters the HUD needs.
    auto glyph = [](char c) -> const char* {
        switch (c) {
            case 'A': return ".###.#...##...#######...##...##...#";
            case 'C': return ".#####....#....#....#....#.....####";
            case 'E': return "######....#....####.#....#....#####";
            case 'G': return ".#####....#....#.####...##...#.###.";
            case 'L': return "#....#....#....#....#....#....#####";
            case 'P': return "####.#...##...#####.#....#....#....";
            case 'R': return "####.#...##...#####.#.#..#..#.#...#";
            case 'S': return ".#####....#.....###.....#....#####.";
            case 'T': return "#####..#....#....#....#....#....#..";
            case '0': return ".###.#...##..###.#.###..##...#.###.";
            case '1': return "..#...##....#....#....#....#...###.";
            case '2': return ".###.#...#....#...#...#...#...#####";
            case '3': return "####.....#....#.###.....#....#####.";
            case '/': return "....#....#...#...#...#...#....#....";
            default: return "...................................";
        }
    };
    std::vector<Vertex> vertices;
    auto addQuad = [&](float x, float y, float w, float h, XMFLOAT3 color, float alpha) {
        const float corners[4][2] = {{x, y}, {x + w, y}, {x + w, y - h}, {x, y - h}};
        const int order[6] = {0, 1, 2, 0, 2, 3};
        for (int index : order) {
            Vertex vertex{};
            vertex.position = {corners[index][0], corners[index][1], alpha};
            vertex.normal = {0.0f, 0.0f, 1.0f};
            vertex.color = color;
            vertices.push_back(vertex);
        }
    };
    auto addText = [&](const std::string& text, float x, float y, float pixel,
                       XMFLOAT3 color) {
        float cursor = x;
        for (char c : text) {
            const char* rows = glyph(c);
            for (int row = 0; row < 7; ++row) {
                for (int col = 0; col < 5; ++col) {
                    if (rows[row * 5 + col] == '#') {
                        addQuad(cursor + col * pixel, y - row * pixel, pixel * 0.92f,
                                pixel * 0.92f, color, 1.0f);
                    }
                }
            }
            cursor += pixel * 6.0f;
        }
    };
    float aspect = static_cast<float>(g_windowWidth) / std::max(1, g_windowHeight);
    float px = 0.012f;
    float py = px * aspect;
    int openCount = 0;
    bool nearGate = false;
    for (const auto& gate : g_gates) {
        if (gate.opened) {
            ++openCount;
        } else {
            float dx = g_playerPosition.x - gate.position.x;
            float dz = g_playerPosition.z - gate.position.z;
            if (dx * dx + dz * dz < 16.0f) {
                nearGate = true;
            }
        }
    }
    // Gate counter panel, top-left.
    addQuad(-0.98f, 0.98f, px * 62.0f, py * 11.0f, {0.08f, 0.12f, 0.18f}, 0.55f);
    addText("GATES " + std::to_string(openCount) + "/3", -0.96f, 0.95f, px,
            {0.95f, 0.97f, 1.0f});
    if (nearGate && !g_cleared) {
        addQuad(-0.30f, -0.72f, px * 52.0f, py * 11.0f, {0.08f, 0.12f, 0.18f}, 0.55f);
        addText("PRESS E", -0.20f, -0.75f, px, {1.0f, 0.9f, 0.6f});
    }
    if (g_cleared) {
        float big = 0.045f;
        addQuad(-0.62f, 0.38f, big * 32.0f, big * aspect * 11.0f,
                {0.08f, 0.12f, 0.18f}, 0.65f);
        addText("CLEAR", -0.52f, 0.30f, big, {1.0f, 0.92f, 0.55f});
    }
    if (vertices.empty()) {
        return;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(g_context->Map(g_hudVertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                              &mapped))) {
        return;
    }
    memcpy(mapped.pData, vertices.data(), vertices.size() * sizeof(Vertex));
    g_context->Unmap(g_hudVertexBuffer.Get(), 0);
    UINT stride = sizeof(Vertex);
    UINT offset = 0;
    const float blendFactor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    g_context->OMSetBlendState(g_waterBlendState.Get(), blendFactor, 0xffffffff);
    g_context->OMSetDepthStencilState(g_waterDepthState.Get(), 0);
    g_context->IASetVertexBuffers(0, 1, g_hudVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->VSSetShader(g_hudVertexShader.Get(), nullptr, 0);
    g_context->PSSetShader(g_hudPixelShader.Get(), nullptr, 0);
    g_context->Draw(static_cast<UINT>(vertices.size()), 0);
    g_context->OMSetBlendState(nullptr, blendFactor, 0xffffffff);
    g_context->OMSetDepthStencilState(nullptr, 0);
}

bool BuildWaterfall() {
    // A curved sheet falling from the cliff gap into the river's north end.
    const int rows = 17;
    const int columns = 9;
    // The cliff gap and the river below are about 7m wide; the fall is a
    // little narrower at the lip and spreads slightly as it drops.
    const float topHalfWidth = 2.7f;
    const float bottomHalfWidth = 3.4f;
    // Match the top to the cliff lip: sample the terrain just north of the gap.
    auto terrainHeightAt = [](float worldX, float worldZ) {
        int px = static_cast<int>((worldX / kWorldWidth + 0.5f) * (g_heightmapWidth - 1));
        int py = static_cast<int>((0.5f - worldZ / kWorldDepth) * (g_heightmapHeight - 1));
        return SampleHeight(g_heights, g_heightmapWidth, g_heightmapHeight, px, py);
    };
    float lipHeight = terrainHeightAt(g_riverStart.x, g_riverStart.z + 4.0f);
    const float topHeight = std::max(lipHeight + 1.2f, g_riverStart.y + 4.5f);
    const float bottomHeight = g_riverStart.y + 0.2f;
    std::vector<Vertex> vertices;
    for (int row = 0; row < rows; ++row) {
        float fall = static_cast<float>(row) / (rows - 1);  // 0 top, 1 bottom
        float y = topHeight + (bottomHeight - topHeight) * fall;
        // The sheet leans out as it falls, like water leaving the cliff lip.
        float z = g_riverStart.z + 2.5f - fall * fall * 3.5f;
        for (int column = 0; column < columns; ++column) {
            float across = -1.0f + 2.0f * column / (columns - 1);
            Vertex vertex{};
            float halfWidth = topHalfWidth + (bottomHalfWidth - topHalfWidth) * fall;
            vertex.position = {g_riverStart.x + across * halfWidth, y,
                               z + (1.0f - across * across) * 0.4f};
            vertex.normal = {0.0f, 0.0f, -1.0f};
            vertex.color = {across, fall, 0.0f};
            vertices.push_back(vertex);
        }
    }
    std::vector<uint32_t> indices;
    for (int row = 0; row + 1 < rows; ++row) {
        for (int column = 0; column + 1 < columns; ++column) {
            uint32_t a = static_cast<uint32_t>(row * columns + column);
            uint32_t b = a + 1;
            uint32_t c = a + static_cast<uint32_t>(columns);
            uint32_t d = c + 1;
            indices.insert(indices.end(), {a, b, c, b, d, c});
        }
    }
    g_waterfallIndexCount = static_cast<UINT>(indices.size());
    D3D11_BUFFER_DESC vertexDesc{};
    vertexDesc.ByteWidth = static_cast<UINT>(vertices.size() * sizeof(Vertex));
    vertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vertexData{};
    vertexData.pSysMem = vertices.data();
    if (FAILED(g_device->CreateBuffer(&vertexDesc, &vertexData, &g_waterfallVertexBuffer))) {
        return false;
    }
    D3D11_BUFFER_DESC indexDesc{};
    indexDesc.ByteWidth = static_cast<UINT>(indices.size() * sizeof(uint32_t));
    indexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA indexData{};
    indexData.pSysMem = indices.data();
    return SUCCEEDED(g_device->CreateBuffer(&indexDesc, &indexData, &g_waterfallIndexBuffer));
}

bool CompileShaders() {
    ComPtr<ID3DBlob> vsBlob;
    ComPtr<ID3DBlob> psBlob;
    ComPtr<ID3DBlob> errors;
    HRESULT hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr,
                            "VSMain", "vs_5_0", 0, 0, &vsBlob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            g_shaderError.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                 errors->GetBufferSize());
        }
        return false;
    }
    hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr,
                    "PSMain", "ps_5_0", 0, 0, &psBlob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            g_shaderError.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                 errors->GetBufferSize());
        }
        return false;
    }
    if (FAILED(g_device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                            nullptr, &g_vertexShader))) {
        return false;
    }
    if (FAILED(g_device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(),
                                           nullptr, &g_pixelShader))) {
        return false;
    }
    ComPtr<ID3DBlob> waterVsBlob;
    hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr,
                    "WaterVSMain", "vs_5_0", 0, 0, &waterVsBlob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            g_shaderError.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                 errors->GetBufferSize());
        }
        return false;
    }
    if (FAILED(g_device->CreateVertexShader(waterVsBlob->GetBufferPointer(),
                                            waterVsBlob->GetBufferSize(),
                                            nullptr, &g_waterVertexShader))) {
        return false;
    }
    ComPtr<ID3DBlob> waterBlob;
    hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr,
                    "WaterPSMain", "ps_5_0", 0, 0, &waterBlob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            g_shaderError.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                 errors->GetBufferSize());
        }
        return false;
    }
    if (FAILED(g_device->CreatePixelShader(waterBlob->GetBufferPointer(),
                                           waterBlob->GetBufferSize(),
                                           nullptr, &g_waterPixelShader))) {
        return false;
    }
    ComPtr<ID3DBlob> waterfallBlob;
    hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr,
                    "WaterfallPSMain", "ps_5_0", 0, 0, &waterfallBlob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            g_shaderError.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                 errors->GetBufferSize());
        }
        return false;
    }
    if (FAILED(g_device->CreatePixelShader(waterfallBlob->GetBufferPointer(),
                                           waterfallBlob->GetBufferSize(),
                                           nullptr, &g_waterfallPixelShader))) {
        return false;
    }
    ComPtr<ID3DBlob> hudVsBlob;
    hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr,
                    "HudVSMain", "vs_5_0", 0, 0, &hudVsBlob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            g_shaderError.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                 errors->GetBufferSize());
        }
        return false;
    }
    if (FAILED(g_device->CreateVertexShader(hudVsBlob->GetBufferPointer(),
                                            hudVsBlob->GetBufferSize(),
                                            nullptr, &g_hudVertexShader))) {
        return false;
    }
    ComPtr<ID3DBlob> hudPsBlob;
    hr = D3DCompile(kShaderSource, strlen(kShaderSource), nullptr, nullptr, nullptr,
                    "HudPSMain", "ps_5_0", 0, 0, &hudPsBlob, &errors);
    if (FAILED(hr)) {
        if (errors) {
            g_shaderError.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                 errors->GetBufferSize());
        }
        return false;
    }
    if (FAILED(g_device->CreatePixelShader(hudPsBlob->GetBufferPointer(),
                                           hudPsBlob->GetBufferSize(),
                                           nullptr, &g_hudPixelShader))) {
        return false;
    }
    const D3D11_INPUT_ELEMENT_DESC layout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    return SUCCEEDED(g_device->CreateInputLayout(layout, 3, vsBlob->GetBufferPointer(),
                                                 vsBlob->GetBufferSize(), &g_inputLayout));
}

void UpdateCamera(float deltaTime) {
    const float lookSpeed = 1.6f;
    if (GetAsyncKeyState(VK_LEFT) & 0x8000) g_yaw -= lookSpeed * deltaTime;
    if (GetAsyncKeyState(VK_RIGHT) & 0x8000) g_yaw += lookSpeed * deltaTime;
    if (GetAsyncKeyState(VK_UP) & 0x8000) g_pitch += lookSpeed * deltaTime;
    if (GetAsyncKeyState(VK_DOWN) & 0x8000) g_pitch -= lookSpeed * deltaTime;
    g_pitch = std::clamp(g_pitch, -0.15f, 0.9f);

    float speed = (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 11.0f : 5.5f;
    XMFLOAT2 forward{sinf(g_yaw), cosf(g_yaw)};
    XMFLOAT2 right{cosf(g_yaw), -sinf(g_yaw)};
    XMFLOAT2 move{0.0f, 0.0f};
    if (GetAsyncKeyState('W') & 0x8000) { move.x += forward.x; move.y += forward.y; }
    if (GetAsyncKeyState('S') & 0x8000) { move.x -= forward.x; move.y -= forward.y; }
    if (GetAsyncKeyState('D') & 0x8000) { move.x += right.x; move.y += right.y; }
    if (GetAsyncKeyState('A') & 0x8000) { move.x -= right.x; move.y -= right.y; }
    float moveLength = std::sqrt(move.x * move.x + move.y * move.y);
    XMFLOAT3 previousPosition = g_playerPosition;
    if (moveLength > 0.0f) {
        move.x /= moveLength;
        move.y /= moveLength;
        g_playerPosition.x = std::clamp(g_playerPosition.x + move.x * speed * deltaTime,
                                        -58.0f, 58.0f);
        g_playerPosition.z = std::clamp(g_playerPosition.z + move.y * speed * deltaTime,
                                        -43.0f, 43.0f);
        g_playerYaw = std::atan2(move.x, move.y);
    }
    // The river is too deep and fast to wade: it can only be crossed on
    // the lowered bridge. The banks stay reachable so the river gates
    // can still be opened from the shore.
    auto riverDistance = [](float x, float z) {
        float best = 1e9f;
        for (const auto& point : g_riverCentre) {
            float dx = x - point.x;
            float dz = z - point.y;
            best = std::min(best, dx * dx + dz * dz);
        }
        return std::sqrt(best);
    };
    bool onBridge = g_bridgeAngle < 0.03f
                    && std::abs(g_playerPosition.z - g_bridgeCentre.z) < 2.2f
                    && g_playerPosition.x > g_bridgeCentre.x - 8.5f
                    && g_playerPosition.x < g_bridgeCentre.x + 8.5f;
    if (!onBridge && riverDistance(g_playerPosition.x, g_playerPosition.z) < 3.0f) {
        // Slide along the bank instead of stopping dead.
        if (riverDistance(g_playerPosition.x, previousPosition.z) >= 3.0f) {
            g_playerPosition.z = previousPosition.z;
        } else if (riverDistance(previousPosition.x, g_playerPosition.z) >= 3.0f) {
            g_playerPosition.x = previousPosition.x;
        } else {
            g_playerPosition.x = previousPosition.x;
            g_playerPosition.z = previousPosition.z;
        }
        onBridge = g_bridgeAngle < 0.03f
                   && std::abs(g_playerPosition.z - g_bridgeCentre.z) < 2.2f
                   && g_playerPosition.x > g_bridgeCentre.x - 8.5f
                   && g_playerPosition.x < g_bridgeCentre.x + 8.5f;
    }
    g_playerPosition.y = onBridge
        ? g_bridgeCentre.y + 0.2f
        : TerrainHeightAt(g_playerPosition.x, g_playerPosition.z);

    // Sluice gates: press E nearby to open. Flow rises with each gate.
    int openCount = 0;
    for (auto& gate : g_gates) {
        float dx = g_playerPosition.x - gate.position.x;
        float dz = g_playerPosition.z - gate.position.z;
        if (!gate.opened && dx * dx + dz * dz < 16.0f
            && (GetAsyncKeyState('E') & 0x8000)) {
            gate.opened = true;
        }
        if (gate.opened) {
            gate.openAmount = std::min(1.0f, gate.openAmount + deltaTime * 0.5f);
            ++openCount;
        }
    }
    g_flow = 0.25f + 0.25f * openCount;
    if (openCount == 3) {
        g_bridgeAngle = std::max(0.0f, g_bridgeAngle - deltaTime * 0.12f);
    }
    // Clear: reach the viewing deck after crossing.
    float deckDx = g_playerPosition.x - g_deckPosition.x;
    float deckDz = g_playerPosition.z - g_deckPosition.z;
    if (!g_cleared && deckDx * deckDx + deckDz * deckDz < 16.0f) {
        g_cleared = true;
    }

    // Third-person camera behind the player.
    float distance = 11.0f;
    g_cameraPosition = {
        g_playerPosition.x - forward.x * distance,
        g_playerPosition.y + 4.0f + g_pitch * 6.0f,
        g_playerPosition.z - forward.y * distance};
}

void Render() {
    const float clearColor[4] = {0.62f, 0.74f, 0.86f, 1.0f};  // pale morning sky
    g_context->ClearRenderTargetView(g_renderTargetView.Get(), clearColor);
    g_context->ClearDepthStencilView(g_depthStencilView.Get(),
                                     D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(g_windowWidth);
    viewport.Height = static_cast<float>(g_windowHeight);
    viewport.MaxDepth = 1.0f;
    g_context->RSSetViewports(1, &viewport);
    g_context->OMSetRenderTargets(1, g_renderTargetView.GetAddressOf(), g_depthStencilView.Get());

    XMVECTOR eye = XMLoadFloat3(&g_cameraPosition);
    XMVECTOR target = XMVectorSet(g_playerPosition.x, g_playerPosition.y + 1.6f,
                                  g_playerPosition.z, 1.0f);
    XMMATRIX view = XMMatrixLookAtLH(eye, target, XMVectorSet(0, 1, 0, 0));
    float aspect = static_cast<float>(g_windowWidth) / std::max(1, g_windowHeight);
    XMMATRIX projection = XMMatrixPerspectiveFovLH(XMConvertToRadians(60.0f), aspect, 0.1f, 500.0f);

    ConstantBuffer constants{};
    constants.world = XMMatrixIdentity();
    constants.worldViewProjection = view * projection;
    // Low morning sun from the east.
    XMVECTOR sun = XMVector3Normalize(XMVectorSet(0.8f, 0.35f, 0.2f, 0.0f));
    XMStoreFloat4(&constants.lightDirection, sun);
    constants.params = {g_elapsedTime, g_flow, 1.0f, 0.0f};
    constants.cameraPosition = {g_cameraPosition.x, g_cameraPosition.y, g_cameraPosition.z, 1.0f};

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        memcpy(mapped.pData, &constants, sizeof(constants));
        g_context->Unmap(g_constantBuffer.Get(), 0);
    }

    UINT stride = sizeof(Vertex);
    UINT offset = 0;
    g_context->IASetInputLayout(g_inputLayout.Get());
    g_context->IASetVertexBuffers(0, 1, g_vertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_indexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_context->VSSetShader(g_vertexShader.Get(), nullptr, 0);
    g_context->VSSetConstantBuffers(0, 1, g_constantBuffer.GetAddressOf());
    g_context->PSSetShader(g_pixelShader.Get(), nullptr, 0);
    g_context->PSSetConstantBuffers(0, 1, g_constantBuffer.GetAddressOf());
    g_context->DrawIndexed(g_indexCount, 0, 0);

    // Trees: opaque, same shaders as the terrain.
    g_context->IASetVertexBuffers(0, 1, g_treeVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_treeIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->DrawIndexed(g_treeIndexCount, 0, 0);
    g_context->IASetVertexBuffers(0, 1, g_rockVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_rockIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->DrawIndexed(g_rockIndexCount, 0, 0);

    g_context->IASetVertexBuffers(0, 1, g_structureVertexBuffer.GetAddressOf(), &stride,
                                  &offset);
    g_context->IASetIndexBuffer(g_structureIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->DrawIndexed(g_structureIndexCount, 0, 0);
    g_context->IASetVertexBuffers(0, 1, g_streamVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_streamIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->DrawIndexed(g_streamIndexCount, 0, 0);

    // Bridge: pivots down once all three gates are open.
    constants.world = XMMatrixRotationZ(g_bridgeAngle)
                      * XMMatrixTranslation(g_bridgeCentre.x - 7.0f, g_bridgeCentre.y,
                                            g_bridgeCentre.z);
    if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                                 &mapped))) {
        memcpy(mapped.pData, &constants, sizeof(constants));
        g_context->Unmap(g_constantBuffer.Get(), 0);
    }
    g_context->IASetVertexBuffers(0, 1, g_bridgeVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_bridgeIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->DrawIndexed(g_bridgeIndexCount, 0, 0);

    // Sluice gates: frame stays, board rises as it opens.
    for (const auto& gate : g_gates) {
        constants.world = XMMatrixRotationY(gate.yaw)
                          * XMMatrixTranslation(gate.position.x, gate.position.y,
                                                gate.position.z);
        if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                                     &mapped))) {
            memcpy(mapped.pData, &constants, sizeof(constants));
            g_context->Unmap(g_constantBuffer.Get(), 0);
        }
        g_context->IASetVertexBuffers(0, 1, g_gateFrameVertexBuffer.GetAddressOf(), &stride,
                                      &offset);
        g_context->IASetIndexBuffer(g_gateFrameIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
        g_context->DrawIndexed(g_gateFrameIndexCount, 0, 0);
        constants.world = XMMatrixRotationY(gate.yaw)
                          * XMMatrixTranslation(gate.position.x,
                                                gate.position.y + gate.openAmount * 1.5f,
                                                gate.position.z);
        if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                                     &mapped))) {
            memcpy(mapped.pData, &constants, sizeof(constants));
            g_context->Unmap(g_constantBuffer.Get(), 0);
        }
        g_context->IASetVertexBuffers(0, 1, g_gateBoardVertexBuffer.GetAddressOf(), &stride,
                                      &offset);
        g_context->IASetIndexBuffer(g_gateBoardIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
        g_context->DrawIndexed(g_gateBoardIndexCount, 0, 0);
    }
    constants.world = XMMatrixIdentity();
    if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                                 &mapped))) {
        memcpy(mapped.pData, &constants, sizeof(constants));
        g_context->Unmap(g_constantBuffer.Get(), 0);
    }

    // Waterwheel: rotates around its axle as the flow drives it.
    constants.world = XMMatrixRotationX(g_wheelAngle)
                      * XMMatrixTranslation(g_wheelPosition.x, g_wheelPosition.y,
                                            g_wheelPosition.z);
    if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                                 &mapped))) {
        memcpy(mapped.pData, &constants, sizeof(constants));
        g_context->Unmap(g_constantBuffer.Get(), 0);
    }
    g_context->IASetVertexBuffers(0, 1, g_wheelVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_wheelIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->DrawIndexed(g_wheelIndexCount, 0, 0);
    constants.world = XMMatrixIdentity();
    if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                                 &mapped))) {
        memcpy(mapped.pData, &constants, sizeof(constants));
        g_context->Unmap(g_constantBuffer.Get(), 0);
    }

    // Player: same shaders, moved by its world matrix.
    constants.world = XMMatrixRotationY(g_playerYaw)
                      * XMMatrixTranslation(g_playerPosition.x, g_playerPosition.y,
                                            g_playerPosition.z);
    if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                                 &mapped))) {
        memcpy(mapped.pData, &constants, sizeof(constants));
        g_context->Unmap(g_constantBuffer.Get(), 0);
    }
    g_context->IASetVertexBuffers(0, 1, g_playerVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_playerIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->DrawIndexed(g_playerIndexCount, 0, 0);
    constants.world = XMMatrixIdentity();
    if (SUCCEEDED(g_context->Map(g_constantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0,
                                 &mapped))) {
        memcpy(mapped.pData, &constants, sizeof(constants));
        g_context->Unmap(g_constantBuffer.Get(), 0);
    }

    // River: transparent, drawn after the terrain.
    const float blendFactor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    g_context->OMSetBlendState(g_waterBlendState.Get(), blendFactor, 0xffffffff);
    g_context->OMSetDepthStencilState(g_waterDepthState.Get(), 0);
    g_context->IASetVertexBuffers(0, 1, g_riverVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_riverIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->VSSetShader(g_waterVertexShader.Get(), nullptr, 0);
    g_context->PSSetShader(g_waterPixelShader.Get(), nullptr, 0);
    g_context->DrawIndexed(g_riverIndexCount, 0, 0);

    // Waterfall: same transparent setup, plain vertex shader.
    g_context->VSSetShader(g_vertexShader.Get(), nullptr, 0);
    g_context->IASetVertexBuffers(0, 1, g_waterfallVertexBuffer.GetAddressOf(), &stride, &offset);
    g_context->IASetIndexBuffer(g_waterfallIndexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    g_context->PSSetShader(g_waterfallPixelShader.Get(), nullptr, 0);
    g_context->DrawIndexed(g_waterfallIndexCount, 0, 0);
    g_context->OMSetBlendState(nullptr, blendFactor, 0xffffffff);
    g_context->OMSetDepthStencilState(nullptr, 0);

    DrawHud();
    g_swapChain->Present(1, 0);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = WindowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = kWindowClassName;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&windowClass);

    HWND hwnd = CreateWindowExW(0, kWindowClassName, kWindowTitle, WS_OVERLAPPEDWINDOW,
                                CW_USEDEFAULT, CW_USEDEFAULT, g_windowWidth, g_windowHeight,
                                nullptr, nullptr, instance, nullptr);
    if (hwnd == nullptr) {
        return 1;
    }
    const wchar_t* failure = nullptr;
    if (!InitializeDirectX(hwnd)) {
        failure = L"DirectXの初期化に失敗しました。";
    } else if (!BuildTerrain()) {
        failure = L"地形の作成に失敗しました。ハイトマップの場所を確認してください。";
    } else if (!BuildRiver()) {
        failure = L"川の作成に失敗しました。";
    } else if (!BuildTrees()) {
        failure = L"木の作成に失敗しました。";
    } else if (!BuildRocks()) {
        failure = L"岩の作成に失敗しました。";
    } else if (!BuildPlayer()) {
        failure = L"プレイヤーの作成に失敗しました。";
    } else if (!BuildStructures()) {
        failure = L"橋と展望デッキの作成に失敗しました。";
    } else if (!BuildWaterwheel()) {
        failure = L"水車の作成に失敗しました。";
    } else if (!BuildBridge() || !BuildGates() || !BuildStreams()) {
        failure = L"橋と水門の作成に失敗しました。";
    } else if (!BuildHud()) {
        failure = L"表示の作成に失敗しました。";
    } else if (!BuildWaterfall()) {
        failure = L"滝の作成に失敗しました。";
    } else if (!CompileShaders()) {
        failure = L"シェーダーのコンパイルに失敗しました。";
    }
    if (failure != nullptr) {
        if (!g_shaderError.empty()) {
            MessageBoxA(hwnd, g_shaderError.c_str(), "Shader compile error",
                        MB_OK | MB_ICONERROR);
        } else {
            MessageBoxW(hwnd, failure, kWindowTitle, MB_OK | MB_ICONERROR);
        }
        return 1;
    }

    ShowWindow(hwnd, showCommand);

    LARGE_INTEGER frequency{};
    LARGE_INTEGER previous{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&previous);

    MSG message{};
    while (message.message != WM_QUIT) {
        if (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        } else {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            float deltaTime = static_cast<float>(now.QuadPart - previous.QuadPart) /
                              static_cast<float>(frequency.QuadPart);
            previous = now;
            g_elapsedTime += deltaTime;
            g_wheelAngle += deltaTime * (0.05f + g_flow * 1.2f);
            UpdateCamera(std::min(deltaTime, 0.05f));
            Render();
        }
    }
    CoUninitialize();
    return 0;
}
