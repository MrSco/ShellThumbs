cbuffer ModelViewProjCB : register(b0) {
    row_major matrix gWorldViewProj;
    row_major matrix gWorld;
    float4 gLightDir;
    float4 gCameraPos;
    float4 gBaseColor;
};

struct VS_INPUT {
    float3 Pos : POSITION;
    float3 Normal : NORMAL;
};

struct PS_INPUT {
    float4 Pos : SV_POSITION;
    float3 Normal : NORMAL;
    float3 WorldPos : WORLDPOS;
};

PS_INPUT VSMain(VS_INPUT input) {
    PS_INPUT output;
    output.Pos = mul(float4(input.Pos, 1.0f), gWorldViewProj);
    output.Normal = mul(float4(input.Normal, 0.0f), gWorld).xyz;
    output.WorldPos = mul(float4(input.Pos, 1.0f), gWorld).xyz;
    return output;
}

float4 PSMain(PS_INPUT input) : SV_Target {
    float3 N = normalize(input.Normal);
    float3 L1 = normalize(gLightDir.xyz);
    float3 L2 = normalize(float3(-0.4f, -0.6f, -0.5f));
    float3 V = normalize(gCameraPos.xyz - input.WorldPos);
    float3 H1 = normalize(L1 + V);

    float diff1 = max(dot(N, L1), 0.0f);
    float diff2 = max(dot(N, L2), 0.0f) * 0.25f;
    float spec = pow(max(dot(N, H1), 0.0f), 24.0f) * 0.35f;

    float3 ambient = float3(0.24f, 0.26f, 0.30f);
    float3 base = gBaseColor.rgb;

    float3 finalColor = (ambient + diff1 + diff2) * base + spec * float3(1.0f, 1.0f, 1.0f);
    return float4(finalColor, 1.0f);
}
