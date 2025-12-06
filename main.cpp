#include <vector>
#include <limits>
#include <iostream>
#include <filesystem> // Для проверки существования файла
#include "tgaimage.h"
#include "model.h"
#include "geometry.h"
#include "our_gl.h"

Model* model = NULL;
float* shadowbuffer = NULL;

const int width = 800;
const int height = 800;

Vec3f light_dir(1, 1, 0);
Vec3f       eye(1, 1, 4);
Vec3f    center(0, 0, 0);
Vec3f        up(0, 1, 0);

// Функция для проверки существования файла
bool file_exists(const std::string& filename) {
    std::ifstream file(filename);
    return file.good();
}

// Функция для рисования текстуры на фоне с растяжением
void draw_stretched_background(TGAImage& frame, TGAImage& texture) {
    int fw = frame.get_width();
    int fh = frame.get_height();
    int tw = texture.get_width();
    int th = texture.get_height();

    std::cerr << "Drawing background: frame=" << fw << "x" << fh
        << ", texture=" << tw << "x" << th
        << ", bpp=" << texture.get_bytespp() << std::endl;

    for (int x = 0; x < fw; x++) {
        for (int y = 0; y < fh; y++) {
            // Преобразуем координаты экрана в координаты текстуры
            int tx = (int)((float)x / fw * tw);
            int ty = (int)((float)y / fh * th);

            // Ограничиваем координаты
            tx = std::max(0, std::min(tx, tw - 1));
            ty = std::max(0, std::min(ty, th - 1));

            TGAColor color = texture.get(tx, ty);
            frame.set(x, y, color);
        }
    }
}

// Функция для создания градиентного фона
TGAImage create_gradient_background(int w, int h) {
    TGAImage texture(w, h, TGAImage::RGB);

    for (int x = 0; x < w; x++) {
        for (int y = 0; y < h; y++) {
            // Градиент от темно-синего к светло-голубому
            int r = 30 + (x * 50 / w);
            int g = 60 + (y * 100 / h);
            int b = 120 + ((x + y) * 50 / (w + h));
            texture.set(x, y, TGAColor(r, g, b));
        }
    }

    return texture;
}

struct Shader : public IShader {
    mat<4, 4, float> uniform_M;
    mat<4, 4, float> uniform_MIT;
    mat<4, 4, float> uniform_Mshadow;
    mat<2, 3, float> varying_uv;
    mat<3, 3, float> varying_tri;

    Shader(Matrix M, Matrix MIT, Matrix MS) : uniform_M(M), uniform_MIT(MIT), uniform_Mshadow(MS), varying_uv(), varying_tri() {}

    virtual Vec4f vertex(int iface, int nthvert) {
        varying_uv.set_col(nthvert, model->uv(iface, nthvert));
        Vec4f gl_Vertex = Viewport * Projection * ModelView * embed<4>(model->vert(iface, nthvert));
        varying_tri.set_col(nthvert, proj<3>(gl_Vertex / gl_Vertex[3]));
        return gl_Vertex;
    }

    virtual bool fragment(Vec3f bar, TGAColor& color) {
        Vec4f sb_p = uniform_Mshadow * embed<4>(varying_tri * bar);
        sb_p = sb_p / sb_p[3];
        int idx = int(sb_p[0]) + int(sb_p[1]) * width;
        float shadow = .3 + .7 * (shadowbuffer[idx] < sb_p[2]);
        Vec2f uv = varying_uv * bar;
        Vec3f n = proj<3>(uniform_MIT * embed<4>(model->normal(uv))).normalize();
        Vec3f l = proj<3>(uniform_M * embed<4>(light_dir)).normalize();
        Vec3f r = (n * (n * l * 2.f) - l).normalize();
        float spec = pow(std::max(r.z, 0.0f), model->specular(uv));
        float diff = std::max(0.f, n * l);
        TGAColor c = model->diffuse(uv);
        for (int i = 0; i < 3; i++) color[i] = std::min<float>(20 + c[i] * shadow * (1.2 * diff + .6 * spec), 255);
        return false;
    }
};

struct DepthShader : public IShader {
    mat<3, 3, float> varying_tri;

    DepthShader() : varying_tri() {}

    virtual Vec4f vertex(int iface, int nthvert) {
        Vec4f gl_Vertex = embed<4>(model->vert(iface, nthvert));
        gl_Vertex = Viewport * Projection * ModelView * gl_Vertex;
        varying_tri.set_col(nthvert, proj<3>(gl_Vertex / gl_Vertex[3]));
        return gl_Vertex;
    }

    virtual bool fragment(Vec3f bar, TGAColor& color) {
        Vec3f p = varying_tri * bar;
        color = TGAColor(155, 212, 125) * (p.z / depth);
        return false;
    }
};

int main(int argc, char** argv) {
    if (2 > argc) {
        std::cerr << "Usage: " << argv[0] << " obj/model.obj [background_texture.tga]" << std::endl;
        return 1;
    }

    float* zbuffer = new float[width * height];
    shadowbuffer = new float[width * height];
    for (int i = width * height; --i; ) {
        zbuffer[i] = shadowbuffer[i] = -std::numeric_limits<float>::max();
    }

    model = new Model(argv[1]);
    light_dir.normalize();

    // Загрузка текстуры фона
    TGAImage background_texture;
    bool has_background = false;
    std::string background_filename = "only_background.tga"; // имя текстуры по умолчанию

    if (argc >= 3) {
        background_filename = argv[2];
    }

    std::cerr << "Looking for background texture: " << background_filename << std::endl;

    // Проверяем существование файла
    if (file_exists(background_filename)) {
        std::cerr << "Background file exists, trying to load..." << std::endl;
        has_background = background_texture.read_tga_file(background_filename.c_str());
        if (has_background) {
            std::cerr << "Background texture loaded successfully!" << std::endl;
            std::cerr << "Texture size: " << background_texture.get_width()
                << "x" << background_texture.get_height()
                << ", bpp: " << background_texture.get_bytespp() << std::endl;
            background_texture.flip_vertically();
        }
        else {
            std::cerr << "Failed to load background texture (corrupted file?)" << std::endl;
        }
    }
    else {
        std::cerr << "Background file does not exist!" << std::endl;
    }

    if (!has_background) {
        // Проверяем другие возможные имена файлов
        const char* possible_names[] = {
            "background.tga",
            "bg.tga",
            "texture.tga",
            "tex.tga"
        };

        for (const char* name : possible_names) {
            if (file_exists(name)) {
                std::cerr << "Trying alternative: " << name << std::endl;
                has_background = background_texture.read_tga_file(name);
                if (has_background) {
                    background_filename = name;
                    std::cerr << "Loaded alternative background: " << name << std::endl;
                    background_texture.flip_vertically();
                    break;
                }
            }
        }
    }

    if (!has_background) {
        std::cerr << "Creating gradient background..." << std::endl;
        background_texture = create_gradient_background(width, height);
        std::cerr << "Gradient background created" << std::endl;
    }

    {
        TGAImage depth(width, height, TGAImage::RGB);
        lookat(light_dir, center, up);
        viewport(width / 8, height / 8, width * 3 / 4, height * 3 / 4);
        projection(0);

        DepthShader depthshader;
        Vec4f screen_coords[3];
        for (int i = 0; i < model->nfaces(); i++) {
            for (int j = 0; j < 3; j++) {
                screen_coords[j] = depthshader.vertex(i, j);
            }
            triangle(screen_coords, depthshader, depth, shadowbuffer);
        }
        depth.flip_vertically();
        depth.write_tga_file("depth.tga");
    }

    Matrix M = Viewport * Projection * ModelView;

    {
        TGAImage frame(width, height, TGAImage::RGB);

        // Рисуем фон перед отрисовкой модели
        std::cerr << "Drawing background..." << std::endl;
        draw_stretched_background(frame, background_texture);
        std::cerr << "Background drawn" << std::endl;

        lookat(eye, center, up);
        viewport(width / 8, height / 8, width * 3 / 4, height * 3 / 4);
        projection(-1.f / (eye - center).norm());

        Shader shader(ModelView, (Projection * ModelView).invert_transpose(), M * (Viewport * Projection * ModelView).invert());
        Vec4f screen_coords[3];
        for (int i = 0; i < model->nfaces(); i++) {
            for (int j = 0; j < 3; j++) {
                screen_coords[j] = shader.vertex(i, j);
            }
            triangle(screen_coords, shader, frame, zbuffer);
        }
        frame.flip_vertically();
        frame.write_tga_file("framebuffer.tga");
    }

    delete model;
    delete[] zbuffer;
    delete[] shadowbuffer;
    return 0;
}