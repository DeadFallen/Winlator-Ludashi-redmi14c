#include "shader.hpp"
#include "egl.hpp"

#include <vector>

#define SHADER_LOG_TAG "WinlatorShader"

static bool compileShader(GLuint shader, const char *source, const char *label) {
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled == GL_TRUE) return true;

    GLint logLength = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
    if (logLength > 1) {
        std::vector<GLchar> log(static_cast<size_t>(logLength));
        glGetShaderInfoLog(shader, logLength, nullptr, log.data());
        __android_log_print(ANDROID_LOG_ERROR, SHADER_LOG_TAG, "%s shader compilation failed: %s", label, log.data());
    } else {
        __android_log_print(ANDROID_LOG_ERROR, SHADER_LOG_TAG, "%s shader compilation failed", label);
    }
    return false;
}

Shader::Shader(const char *vertexShader, const char *fragmentShader) {
    programId = glCreateProgram();
    if (!programId) {
        __android_log_print(ANDROID_LOG_ERROR, SHADER_LOG_TAG, "Failed to create GL program");
        return;
    }

    const GLuint vertexShaderId = glCreateShader(GL_VERTEX_SHADER);
    const GLuint fragmentShaderId = glCreateShader(GL_FRAGMENT_SHADER);
    if (!vertexShaderId || !fragmentShaderId) {
        if (vertexShaderId) glDeleteShader(vertexShaderId);
        if (fragmentShaderId) glDeleteShader(fragmentShaderId);
        glDeleteProgram(programId);
        programId = 0;
        __android_log_print(ANDROID_LOG_ERROR, SHADER_LOG_TAG, "Failed to create GL shader objects");
        return;
    }

    const bool vertexCompiled = compileShader(vertexShaderId, vertexShader, "Vertex");
    const bool fragmentCompiled = compileShader(fragmentShaderId, fragmentShader, "Fragment");
    if (!vertexCompiled || !fragmentCompiled) {
        glDeleteShader(vertexShaderId);
        glDeleteShader(fragmentShaderId);
        glDeleteProgram(programId);
        programId = 0;
        return;
    }

    glAttachShader(programId, vertexShaderId);
    glAttachShader(programId, fragmentShaderId);
    glLinkProgram(programId);
    glDeleteShader(vertexShaderId);
    glDeleteShader(fragmentShaderId);

    GLint linked = GL_FALSE;
    glGetProgramiv(programId, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint logLength = 0;
        glGetProgramiv(programId, GL_INFO_LOG_LENGTH, &logLength);
        if (logLength > 1) {
            std::vector<GLchar> log(static_cast<size_t>(logLength));
            glGetProgramInfoLog(programId, logLength, nullptr, log.data());
            __android_log_print(ANDROID_LOG_ERROR, SHADER_LOG_TAG, "GL program link failed: %s", log.data());
        } else {
            __android_log_print(ANDROID_LOG_ERROR, SHADER_LOG_TAG, "GL program link failed");
        }
        glDeleteProgram(programId);
        programId = 0;
        return;
    }

    glGenBuffers(1, &bufferId);
    if (!bufferId) {
        glDeleteProgram(programId);
        programId = 0;
        __android_log_print(ANDROID_LOG_ERROR, SHADER_LOG_TAG, "Failed to create GL vertex buffer");
        return;
    }
    glBindBuffer(GL_ARRAY_BUFFER, bufferId);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quads), quads, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

Shader::~Shader() {
    if (programId) glDeleteProgram(programId);
    if (bufferId) glDeleteBuffers(1, &bufferId);
}

void Shader::use() {
    if (!isValid() || positionLocation < 0) return;
    glUseProgram(programId);
    glBindBuffer(GL_ARRAY_BUFFER, bufferId);
    glEnableVertexAttribArray(positionLocation);
    glVertexAttribPointer(positionLocation, 2, GL_FLOAT, false, 0, 0);
}

void Shader::disable() {
    if (positionLocation >= 0) glDisableVertexAttribArray(positionLocation);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

int Shader::getAttributeLoc(const std::string& name) {
    return attributeLocations[name];
}

int Shader::getUniformLoc(const std::string& name) {
    return uniformLocations[name];
}

DrawableShader::DrawableShader() : Shader(drawable_vert, drawable_frag) {
    positionLocation = glGetAttribLocation(programId, "position");
    viewSizeLocation = glGetUniformLocation(programId, "viewSize");
    textureLocation = glGetUniformLocation(programId, "texture");
    xformLocation = glGetUniformLocation(programId, "xform");
    cursorLocation = glGetUniformLocation(programId, "is_cursor");
    swapColorsLocation = glGetUniformLocation(programId, "swap_colors");

    attributeLocations["position"] = positionLocation;
    uniformLocations["viewSize"] = viewSizeLocation;
    uniformLocations["texture"] = textureLocation;
    uniformLocations["xform"] = xformLocation;
    uniformLocations["is_cursor"] = cursorLocation;
    uniformLocations["swap_colors"] = swapColorsLocation;
}
