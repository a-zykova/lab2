#pragma once
#include <cstdint>
#include <cmath>
#include <string>
#include <vector>
#include <memory>
#include <stdexcept>
#include <algorithm>
#include <sstream>
#include <iomanip>

//  БАЗОВЫЕ ТИПЫ

class Money {
private:
    std::int64_t kopecks_;
public:
    explicit Money(std::int64_t kopecks = 0) : kopecks_(kopecks) {
        if (kopecks < 0) throw std::invalid_argument("Сумма не может быть отрицательной");
    }
    static Money fromRubles(double rubles) {
        if (rubles < 0.0) throw std::invalid_argument("Сумма в рублях не может быть отрицательной");
        return Money(static_cast<std::int64_t>(std::llround(rubles * 100.0)));
    }
    std::int64_t kopecks() const noexcept { return kopecks_; }
    std::string format() const {
        std::ostringstream oss;
        oss << (kopecks_ / 100) << "." << std::setw(2) << std::setfill('0') << (kopecks_ % 100) << " руб.";
        return oss.str();
    }
    Money operator+(const Money& o) const { return Money(kopecks_ + o.kopecks_); }
    Money operator-(const Money& o) const { return Money(o.kopecks_ > kopecks_ ? 0 : kopecks_ - o.kopecks_); }
    Money operator*(int m) const {
        if (m < 0) throw std::invalid_argument("Множитель < 0");
        return Money(kopecks_ * m);
    }
    Money applyPercent(int pct) const {
        if (pct < 0 || pct > 100) throw std::invalid_argument("Процент должен быть 0..100");
        return Money((kopecks_ * pct + 50) / 100);
    }
    bool operator==(const Money& o) const noexcept { return kopecks_ == o.kopecks_; }
    bool operator>(const Money& o) const noexcept { return kopecks_ > o.kopecks_; }
};

class Weight {
private:
    int grams_;
public:
    explicit Weight(int grams = 0) : grams_(grams) {
        if (grams < 0) throw std::invalid_argument("Вес не может быть отрицательным");
    }
    static Weight fromKg(double kg) {
        if (kg < 0.0) throw std::invalid_argument("Вес в кг < 0");
        return Weight(static_cast<int>(std::lround(kg * 1000.0)));
    }
    int grams() const noexcept { return grams_; }
    std::string format() const {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2) << (grams_ / 1000.0) << " кг";
        return oss.str();
    }
    Weight operator+(const Weight& o) const { return Weight(grams_ + o.grams_); }
    Weight operator*(int m) const {
        if (m < 0) throw std::invalid_argument("Множитель веса < 0");
        return Weight(grams_ * m);
    }
    bool operator>(const Weight& o) const noexcept { return grams_ > o.grams_; }
    bool operator<=(const Weight& o) const noexcept { return grams_ <= o.grams_; }
    bool operator==(const Weight& o) const noexcept { return grams_ == o.grams_; }
};

class Quantity {
private:
    int count_;
public:
    explicit Quantity(int count = 0) : count_(count) {
        if (count < 0) throw std::invalid_argument("Количество < 0");
    }
    int value() const noexcept { return count_; }
    void adjust(int delta) {
        if (count_ + delta < 0) throw std::invalid_argument("Остаток < 0");
        count_ += delta;
    }
};

//КАТАЛОГ ТОВАРОВ

class Product {
private:
    inline static int nextId_ = 1;
    int id_;
    std::string title_;
    std::string category_;
    Money unitPrice_;
    Quantity stock_;
    Weight unitWeight_;
protected:
    Product(std::string title, std::string category, Money price, Quantity stock, Weight weight)
        : id_(nextId_++), title_(std::move(title)), category_(std::move(category)),
        unitPrice_(price), stock_(stock), unitWeight_(weight) {
    }
public:
    virtual ~Product() = default;
    int id() const noexcept { return id_; }
    const std::string& title() const noexcept { return title_; }
    const std::string& category() const noexcept { return category_; }
    Money unitPrice() const noexcept { return unitPrice_; }
    Quantity stock() const noexcept { return stock_; }
    Weight unitWeight() const noexcept { return unitWeight_; }
    void setUnitPrice(Money p) { unitPrice_ = p; }
    void adjustStock(int d) { stock_.adjust(d); }
};

class Smartphone : public Product {
public:
    Smartphone(std::string t, Money p, Quantity s, Weight w) : Product(std::move(t), "Electronics", p, s, w) {}
};
class Laptop : public Product {
public:
    Laptop(std::string t, Money p, Quantity s, Weight w) : Product(std::move(t), "Electronics", p, s, w) {}
};
class Jacket : public Product {
public:
    Jacket(std::string t, Money p, Quantity s, Weight w) : Product(std::move(t), "Clothing", p, s, w) {}
};
class Milk : public Product {
public:
    Milk(std::string t, Money p, Quantity s, Weight w) : Product(std::move(t), "Food", p, s, w) {}
};

// ПАТТЕРН НАБЛЮДАТЕЛЬ 

enum class OrderStatus { Created, Paid, Shipped, Delivered, Cancelled };

inline std::string statusToString(OrderStatus s) {
    switch (s) {
    case OrderStatus::Created:   return "Created (Оформлен)";
    case OrderStatus::Paid:      return "Paid (Оплачен)";
    case OrderStatus::Shipped:   return "Shipped (Отправлен)";
    case OrderStatus::Delivered: return "Delivered (Доставлен)";
    case OrderStatus::Cancelled: return "Cancelled (Отменён)";
    }
    return "Unknown";
}

struct OrderStatusEvent {
    int orderId;
    std::string customer;
    OrderStatus previousStatus;
    OrderStatus currentStatus;
    Money orderAmount;
};

class IOrderListener {
public:
    virtual ~IOrderListener() = default;
    virtual void onOrderStatusChanged(const OrderStatusEvent& event) = 0;
};

class OrderPublisher {
private:
    std::vector<IOrderListener*> listeners_;
public:
    virtual ~OrderPublisher() = default;
    void subscribe(IOrderListener* l) {
        if (l && std::find(listeners_.begin(), listeners_.end(), l) == listeners_.end())
            listeners_.push_back(l);
    }
    void unsubscribe(IOrderListener* l) {
        listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), l), listeners_.end());
    }
protected:
    void notifyListeners(const OrderStatusEvent& ev) {
        for (auto* l : listeners_) l->onOrderStatusChanged(ev);
    }
};
