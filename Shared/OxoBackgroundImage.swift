//
//  OxoBackgroundImage.swift
//  Background image behind the whole 1024x335 UI. It is PART OF THE THEME
//  (`OxoKnobTheme.backgroundImage`, JSON `background_image` data URL): the
//  theme editor embeds the picture, the plugin decodes it once per theme
//  change (`SampleStore.knobBackgroundImage`). No image = the base colour.
//

import Foundation
import ImageIO
import SwiftUI
#if canImport(UIKit)
import UIKit
#else
import AppKit
#endif

enum OxoBackgroundImage {
    static let maxPixelSide = 8192

    /// Pixels for a theme image; nil when the bytes are not a decodable
    /// PNG/JPEG within `maxPixelSide` (logged, never an error: the theme
    /// then simply has no image).
    static func decode(_ image: OxoThemeImage?) -> CGImage? {
        guard let image else { return nil }
        guard let source = CGImageSourceCreateWithData(image.data as CFData, nil),
              CGImageSourceGetCount(source) > 0 else {
            NSLog("[OxoBackgroundImage] theme image is not a decodable %@", image.mimeType)
            return nil
        }
        let properties = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any]
        let width = properties?[kCGImagePropertyPixelWidth] as? Int ?? 0
        let height = properties?[kCGImagePropertyPixelHeight] as? Int ?? 0
        guard width > 0, height > 0, width <= maxPixelSide, height <= maxPixelSide else {
            NSLog("[OxoBackgroundImage] theme image %dx%d rejected (max %d px per side)", width, height, maxPixelSide)
            return nil
        }
        guard let decoded = CGImageSourceCreateImageAtIndex(source, 0, nil) else { return nil }
        return normalized(decoded) ?? decoded
    }

    /// Redraws into 8-bit sRGB premultiplied BGRA: indexed, greyscale and
    /// 16-bit PNGs (and odd ICC profiles) render black or wrong through
    /// SwiftUI's `Image` on some paths; a plain bitmap never does.
    private static func normalized(_ image: CGImage) -> CGImage? {
        let width = image.width, height = image.height
        guard let context = CGContext(
            data: nil, width: width, height: height, bitsPerComponent: 8, bytesPerRow: 0,
            space: CGColorSpace(name: CGColorSpace.sRGB) ?? CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue)
        else { return nil }
        context.interpolationQuality = .high
        context.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
        return context.makeImage()
    }
}

// MARK: - Drawing

/// The image behind the UI, fit-width into the design canvas: taller than the
/// canvas = centred and cropped, shorter = top-aligned with the base colour
/// showing below. Never stretched, never upscaled past fit-width, never
/// tiled. Drawn at the source's full resolution so the canvas scale (up to
/// 200%) and HiDPI stay sharp.
struct OxoBackgroundImageView: View {
    let image: CGImage
    var canvas: CGSize = OxoTheme.appSize

    var body: some View {
        let fittedHeight = canvas.width * CGFloat(image.height) / CGFloat(image.width)
        platformImage
            .resizable()
            .interpolation(.high)
            .frame(width: canvas.width, height: fittedHeight)
            .frame(width: canvas.width, height: canvas.height,
                   alignment: fittedHeight > canvas.height ? .center : .top)
            .clipped()
            .allowsHitTesting(false)
    }

    /// The platform image types are the well-trodden path into SwiftUI.
    private var platformImage: Image {
#if canImport(UIKit)
        Image(uiImage: UIImage(cgImage: image))
#else
        Image(nsImage: NSImage(cgImage: image, size: CGSize(width: image.width, height: image.height)))
#endif
    }
}
